// NES core: interpreter, PPU timing (no picture), APU timing (no sound), mappers 0 1 2 3 4 7.
// Needs clang 19 or newer (preserve_none + musttail).
#include "cpu.h"
#include <map>
#include <mutex>
#include <dlfcn.h>

namespace nes {

static constexpr int LN = 341, SKD = 20 * 341 + 339, POLL = 5;
int cfgPO = 7, cfgS0 = 4, cfgIrqD = 1, cfgA12 = 260, cfgDP = 1, cfgV = 20 * 341 + 3, cfgQP = 0, cfgQT = -1,
    cfgQS = 2, cfgQV = 20 * 341 + 2; // calibrated against BizHawk

static u32 crc32(const u8 *d, size_t n) {
  u32 c = ~0u;
  while (n--) {
    c ^= *d++;
    for (int k = 0; k < 8; k++)
      c = c >> 1 ^ (0xEDB88320u & -(c & 1));
  }
  return ~c;
}

static Fn *stubTab[8192];
static u8 openPg[8192];
static std::mutex mtx;

struct AotImg {
  std::vector<Fn *const *> t;
  Fn *const *w;
}; // t[phys8K*4+window] -> 8192 functions

bool Rom::load(const char *p, bool useAot) {
  path = p;
  FILE *f = fopen(p, "rb");
  if (!f) {
    perror(p);
    return false;
  }
  u8 h[16];
  if (fread(h, 1, 16, f) != 16 || memcmp(h, "NES\x1a", 4)) {
    fclose(f);
    fprintf(stderr, "%s: not an iNES file\n", p);
    return false;
  }
  if (h[6] & 4)
    fseek(f, 512, SEEK_CUR);
  prg.resize(h[4] * 0x4000);
  chr.resize(h[5] * 0x2000);
  bool ok =
      fread(prg.data(), 1, prg.size(), f) == prg.size() && fread(chr.data(), 1, chr.size(), f) == chr.size();
  fclose(f);
  if (!ok)
    return false;
  mapper = h[6] >> 4 | (((h[12] | h[13] | h[14] | h[15]) && (h[7] & 0xC) != 8) ? 0 : h[7] & 0xF0);
  if (mapper > 4 && mapper != 7) {
    fprintf(stderr, "mapper %d not supported\n", mapper);
    return false;
  }
  if (prg.size() == 0x4000) {
    prg.resize(0x8000);
    memcpy(&prg[0x4000], &prg[0], 0x4000);
  }
  vert = h[6] & 1;
  four = h[6] & 8;
  chrRam = chr.empty();
  wram = mapper == 1 || mapper == 4 || (h[6] & 2);
  prg8 = prg.size() >> 13;
  chr1 = chrRam ? 8 : chr.size() >> 10;
  crc = crc32(prg.data(), prg.size()) ^ crc32(chr.data(), chr.size()) * 3;
  stateSize = (offsetof(State, opt) + (wram ? 0x2000 : 0) + (chrRam ? 0x2000 : 0) + 63) & ~size_t(63);
  static_assert(offsetof(State, opt) % 64 == 0);
  std::lock_guard<std::mutex> g(mtx);
  for (auto &q : stubTab)
    q = nes_interp;
  for (int i = 0; i < 8192; i++)
    openPg[i] = (0x6000 + i) >> 8;
  auto *im = new AotImg;
  im->t.assign(prg8 * 4, stubTab);
  im->w = stubTab;
  aot = im;
  if (useAot && !getenv("MOS_SLOW")) {
    const char *e = getenv("MOS_FAST");
    std::string d = e ? e : "build/fast";
    char b[32];
    snprintf(b, 32, "/%08x.so", crc);
    if (void *l = dlopen((d + b).c_str(), RTLD_NOW | RTLD_LOCAL)) {
      auto *t = (AotTab *)dlsym(l, "aot_table");
      if (t && t->crc == crc && t->ver == AOTVER) {
        *t->api = Api{nes_interp, nes_rd, nes_wr, nes_spin};
        std::vector<Fn **> w(prg8 * 4 + 4, nullptr);
        for (u32 i = 0; i < t->n; i++) {
          const u32 k = t->key[i], j = (k >> 16) * 4 + ((k >> 13) & 3);
          if (!w[j]) {
            w[j] = new Fn *[8192];
            memcpy(w[j], stubTab, sizeof stubTab);
            if ((k >> 16) == (u32)prg8)
              im->w = w[j];
            else
              im->t[j] = w[j];
          }
          w[j][k & 0x1FFF] = t->fn[i];
        }
        hasAot = true;
      } else
        fprintf(stderr, "%s: made by another version, running without it (use \"mos fast\" again)\n", b + 1);
    }
  }
  return true;
}

// ---- mapping
static inline u32 chrA(const Nes *s, u32 q) {
  return s->chr[q >> 10] * 0x400u + (q & 0x3FF);
}

static inline u8 chrR(const Nes *s, u32 q) {
  u32 k = chrA(s, q);
  return s->chrram ? s->chrram[k & 0x1FFF] : s->rom->chr[k];
}

static inline u32 nt(const Nes *s, u32 q) {
  q &= 0xFFF;
  switch (s->mir) {
  case 0:
    return q & 0x7FF; /*vertical*/
  case 1:
    return ((q >> 1) & 0x400) | (q & 0x3FF);
  case 2:
    return q & 0x3FF;
  default:
    return 0x400 | (q & 0x3FF);
  }
}

void Nes::remap() {
  memcpy(kb, bank, 4);
  auto *im = (const AotImg *)rom->aot;
  const u8 *P = rom->prg.data();
  disp[3] = useAot ? im->w : stubTab;
  for (int i = 0; i < 4; i++) {
    pg[4 + i] = P + bank[i] * 0x2000u;
    disp[4 + i] = useAot ? im->t[bank[i] * 4 + i] : stubTab;
  }
}

static void setBanks(Nes *s, u32 b0, u32 b1, u32 b2, u32 b3) {
  const u32 n = s->rom->prg8;
  s->bank[0] = b0 % n;
  s->bank[1] = b1 % n;
  s->bank[2] = b2 % n;
  s->bank[3] = b3 % n;
  s->remap();
}

static void mapSync(Nes *s) {
  const u8 *m = s->m;
  const int n = s->rom->prg8, cn = s->rom->chr1;
  auto C = [&](int i, u32 b) { s->chr[i] = b % cn; };
  switch (s->rom->mapper) {
  case 0:
    setBanks(s, 0, 1, 2, 3);
    for (int i = 0; i < 8; i++)
      C(i, i);
    break;
  case 1: {
    const int c = m[2];
    int p = m[5] & 15;
    if ((c & 12) == 12)
      setBanks(s, p * 2, p * 2 + 1, n - 2, n - 1);
    else if ((c & 12) == 8)
      setBanks(s, 0, 1, p * 2, p * 2 + 1);
    else {
      p &= 14;
      setBanks(s, p * 2, p * 2 + 1, p * 2 + 2, p * 2 + 3);
    }
    if (c & 16)
      for (int i = 0; i < 4; i++) {
        C(i, m[3] * 4 + i);
        C(4 + i, m[4] * 4 + i);
      }
    else
      for (int i = 0; i < 8; i++)
        C(i, (m[3] & ~1) * 4 + i);
    static const u8 M[4] = {2, 3, 0, 1};
    s->mir = M[c & 3];
    break;
  }
  case 2:
    setBanks(s, m[0] * 2, m[0] * 2 + 1, n - 2, n - 1);
    for (int i = 0; i < 8; i++)
      C(i, i);
    break;
  case 3:
    setBanks(s, 0, 1, 2, 3);
    for (int i = 0; i < 8; i++)
      C(i, m[0] * 8 + i);
    break;
  case 7: {
    int b = (m[0] & 7) * 4;
    setBanks(s, b, b + 1, b + 2, b + 3);
    for (int i = 0; i < 8; i++)
      C(i, i);
    s->mir = (m[0] & 16) ? 3 : 2;
    break;
  }
  case 4: {
    const u8 *r = m + 1;
    int b6 = r[6] & 63, b7 = r[7] & 63;
    if (m[0] & 0x40)
      setBanks(s, n - 2, b7, b6, n - 1);
    else
      setBanks(s, b6, b7, n - 2, n - 1);
    const int x = (m[0] & 0x80) ? 4 : 0;
    C(0 ^ x, r[0] & ~1);
    C(1 ^ x, r[0] | 1);
    C(2 ^ x, r[1] & ~1);
    C(3 ^ x, r[1] | 1);
    for (int i = 0; i < 4; i++)
      C((4 + i) ^ x, r[2 + i]);
    break;
  }
  }
}

// ---- PPU
static inline bool ren(const Nes *s) {
  return s->mask & 0x18;
}

static inline u32 incY(u32 v) {
  if ((v & 0x7000) != 0x7000)
    return v + 0x1000;
  v &= ~0x7000u;
  u32 y = (v >> 5) & 31;
  if (y == 29) {
    y = 0;
    v ^= 0x800;
  } else if (y == 31)
    y = 0;
  else
    y++;
  return (v & ~0x3E0u) | y << 5;
}

// first dot offset inside visible line L (0-239) at which the sprite 0 hit shows, or -1. v = scroll address
// during that line
static int s0line(const Nes *s, int L, u32 v) {
  if ((s->mask & 0x18) != 0x18)
    return -1;
  const int h = (s->ctrl & 0x20) ? 16 : 8;
  int row = L - 1 - s->oam[0];
  if (row < 0 || row >= h)
    return -1;
  const u8 at = s->oam[2];
  if (at & 0x80)
    row = h - 1 - row;
  u32 q;
  if (h == 16)
    q = ((s->oam[1] & 1) ? 0x1000 : 0) | (s->oam[1] & 0xFE) << 4 | (row & 8) << 1 | (row & 7);
  else
    q = ((s->ctrl & 8) ? 0x1000 : 0) | s->oam[1] << 4 | row;
  u8 b = chrR(s, q) | chrR(s, q | 8);
  if (!b)
    return -1;
  if (at & 0x40)
    b = __builtin_bitreverse8(b);
  const int x0 = s->oam[3];
  u32 bits = 0;
  for (int k = 0; k < 2; k++) {
    const u32 cx = (v & 31) + ((x0 + s->fx) >> 3) + k, vv = ((v & ~31u) | (cx & 31)) ^ ((cx & 32) << 5);
    const u8 tile = s->vram[nt(s, vv)];
    const u32 pa = ((s->ctrl & 0x10) ? 0x1000 : 0) | tile << 4 | ((v >> 12) & 7);
    bits = bits << 8 | (u8)(chrR(s, pa) | chrR(s, pa | 8));
  }
  const u8 bg = bits >> (8 - ((x0 + s->fx) & 7));
  u8 hit = b & bg;
  if ((s->mask & 6) != 6)
    for (int i = 0; i < 8; i++)
      if (x0 + i < 8)
        hit &= ~(0x80 >> i);
  for (int i = 0; i < 8; i++)
    if (x0 + i >= 255)
      hit &= ~(0x80 >> i);
  if (!hit)
    return -1;
  if (s->qn)
    return x0;
  return x0 + __builtin_clz((u32)hit << 24);
}

// bring v and the sprite 0 flag up to time t (t relative to this frame's vblank start). pl = next line whose
// dot 256 is still to come: 0 = prerender, 1.. = visible 0.. rd: the caller looks at the flag now. A hit at
// the right edge shows after dot 257: the line then stays open for a reader; for everybody else the flag is
// set at once (no $2002 read can follow within those few dots)
static void ppuSync(Nes *s, i32 t, bool rd = false) {
  if (t < 20 * LN || s->pl > 240)
    return;
  while (s->pl <= 240) {
    const i32 ls = (20 + s->pl) * LN;
    const bool on = ren(s);
    if (!on) { // nothing moves
      i32 k = (t - ls - 257) >= 0 ? (t - ls - 257) / LN + 1 : 0;
      if (k > 241 - s->pl)
        k = 241 - s->pl;
      if (!k)
        return;
      s->pl += k;
      continue;
    }
    if (s->pl == 0) {
      if (t < ls + 257)
        return;
      s->v = (s->v & ~0x41F) | (s->tt & 0x41F);
      if (t < ls + 304) { /* vertical copy happens until 304; the caller may still change tt */
        return;
      }
      s->v = (s->v & ~0x7BE0) | (s->tt & 0x7BE0);
      s->pl = 1;
      continue;
    }
    const int L = s->pl - 1;
    if (!(s->stat & 0x40) && (s->mask & 0x18) == 0x18 && L > s->oam[0] && L <= s->oam[0] + 16) {
      int d = s0line(s, L, s->v);
      if (d >= 0 && (ls + d + (s->qn ? cfgQS : cfgS0) <= t || (!rd && t >= ls + 257)))
        s->stat |= 0x40;
      else if (d >= 0)
        return;
    }
    if (t < ls + 257)
      return;
    s->v = incY(s->v);
    s->v = (s->v & ~0x41F) | (s->tt & 0x41F);
    s->pl++;
    // many lines at once when sprite 0 cannot matter
    i32 k = (t - (20 + s->pl) * LN - 257);
    if (k >= 0) {
      k = k / LN + 1;
      if (k > 241 - s->pl)
        k = 241 - s->pl;
      if (!(s->stat & 0x40) && (s->mask & 0x18) == 0x18) {
        int to = s->oam[0] + 1;
        if (s->pl - 1 <= s->oam[0] + 16) {
          int m = to - (s->pl - 1);
          if (m < k)
            k = m;
        }
      }
      if (k > 1) {
        u32 y = ((s->v >> 5) & 31) * 8 + ((s->v >> 12) & 7);
        if (y < 240) {
          y += k;
          u32 v = s->v & ~0x73E0u;
          if (y >= 240) {
            y -= 240;
            v ^= 0x800;
          }
          if (y < 240) {
            s->v = v | ((y >> 3) << 5) | ((y & 7) << 12);
            s->pl += k;
          }
        }
      }
    }
  }
}

// earliest time > now at which $2002 may read differently because of sprite 0, if nobody writes to the PPU
// (INT32_MAX: no hit this frame)
static i32 s0next(Nes *s, i32 t) {
  if ((s->stat & 0x40) || (s->mask & 0x18) != 0x18)
    return INT32_MAX;
  State &o = *s;
  u32 v = o.v;
  int pl = o.pl;
  if (pl == 0) {
    v = o.tt;
    pl = 1;
  }
  for (; pl <= 240; pl++) {
    const int L = pl - 1;
    if (L > s->oam[0] + 16)
      break;
    if (L > s->oam[0]) {
      int d = s0line(s, L, v);
      if (d >= 0)
        return (20 + pl) * LN + d + (s->qn ? cfgQS : cfgS0);
    }
    v = incY(v);
    v = (v & ~0x41F) | (o.tt & 0x41F);
  }
  return INT32_MAX;
}

// sprite overflow ($2002 bit 5), NESHawk's evaluation: dot 64 + 2 per sprite looked at + 6 more per sprite
// copied; after 8 sprites the hardware bug (walks through the bytes diagonally). ovl = next visible line not
// looked at yet.
// ovLine: dot of line L at which the flag is set, or -1
static int ovLine(const Nes *s, int L, int h) {
  int c = 65, n = 0, o = 0;
  auto in = [&](int q) { return (unsigned)(L - s->oam[q & 255]) < (unsigned)h; };
  while (o < 256 && n < 8) {
    if (in(o)) {
      const bool e = in(o + 3);
      o += 4;
      if (!e)
        o &= 0x1FC;
      n++;
      c += 8;
    } else {
      o = (o + 4) & 0x1FC;
      c += 2;
    }
  }
  if (n < 8)
    return -1;
  while (o < 256 && c < 256) {
    if (in(o))
      return c;
    o++;
    if (o & 3)
      o += 4;
    c += 2;
  }
  return -1;
}

// first moment >= the start of line ovl at which the flag is set, looking at lines that start before lim
// (frame time); -> INT32_MAX if none. Lines without it are skipped for good
static i32 ovNext(Nes *s, i32 lim) {
  if (!ren(s))
    return INT32_MAX;
  const int h = (s->ctrl & 0x20) ? 16 : 8;
  i32 last = (lim - 21 * LN) / LN + 1;
  if (lim < 21 * LN)
    return INT32_MAX;
  if (last > 240)
    last = 240;
  if (s->ovl >= last)
    return INT32_MAX;
  signed char d[288] = {0};
  int low = 0;
  for (int i = 0; i < 256; i += 4) {
    const int y = s->oam[i];
    if (y < 240) {
      d[y]++;
      d[y + h]--;
      low++;
    }
  }
  if (low >= 8) {
    int k = 0;
    for (int L = 0; L < last; L++) {
      k += d[L];
      if (k >= 8 && L >= s->ovl) {
        const int c = ovLine(s, L, h);
        if (c >= 0)
          return (21 + L) * LN + c + cfgS0;
      }
    }
  }
  return INT32_MAX;
}

static void ovSync(Nes *s, i32 t) {
  if (s->qn || s->ovl >= 240 || t < 21 * LN)
    return;
  if (s->stat & 0x20) {
    s->ovl = 240;
    return;
  }
  const i32 a = ovNext(s, t);
  if (a <= t) {
    s->stat |= 0x20;
    s->ovl = 240;
    return;
  }
  i32 L = (t - 21 * LN - 256 - cfgS0) / LN;
  if (t < 21 * LN + 256 + cfgS0)
    return;
  L++;
  if (L > 240)
    L = 240;
  if (L > s->ovl)
    s->ovl = L;
}

static void setLines(Nes *s) {
  s->mmcLine = 0;
  s->mmcNext = s->rom->mapper == 4
                   ? s->fst + 20 * LN + cfgA12 + (((s->ctrl & 0x18) == 0x10 && !(s->ctrl & 0x20)) ? 64 : 0)
                   : INT32_MAX;
}

static void clockIrq(Nes *s) {
  if (!ren(s))
    return;
  if (s->irqCnt == 0 || s->irqRe) {
    s->irqCnt = s->irqLat;
    s->irqRe = 0;
  } else
    s->irqCnt--;
  if (s->irqCnt == 0 && s->irqEn) {
    if (!(s->irqLine & 1))
      s->irqAt = s->mmcNext + cfgIrqD;
    s->irqLine |= 1;
  }
}

static void catchUp(Nes *s, i32 t) {
  for (;;) {
    if (!s->skDone && t >= s->fst + SKD) {
      s->skDone = 1;
      ppuSync(s, SKD);
      if (s->odd && ren(s)) {
        s->skip = 1;
        if (s->mmcNext != INT32_MAX)
          s->mmcNext--;
      }
    }
    const i32 end = s->fst + FR - (s->skip ? 1 : 0);
    if (s->mmcNext <= t && s->mmcNext < end) {
      clockIrq(s);
      s->mmcLine++;
      s->mmcNext = s->mmcLine < 241 ? s->mmcNext + LN : INT32_MAX;
      continue;
    }
    if (t >= end + 1) {
      ppuSync(s, FR + 1);
      ovSync(s, FR + 1);
      if (ren(s))
        s->oamaddr = 0;
      s->pl = 0;
      s->fst = end;
      s->odd ^= 1;
      s->skDone = s->skip = 0;
      s->stat |= 0x80;
      if (s->ctrl & 0x80) {
        s->nmiPend = 1;
        s->nmiAt = s->qn ? end + 5 : end + 1;
      }
      s->newFrame = 1;
      s->nframe++;
      s->vblClr = 0;
      setLines(s);
      continue;
    }
    break;
  }
  if (!s->vblClr && t >= s->fst + (s->qn ? cfgQV : cfgV)) {
    s->stat = 0;
    s->vblClr = 1;
    s->ovl = 0;
    if (!s->qn && s->oamaddr >= 8 && ren(s)) {
      const int o = s->oamaddr & 0xF8;
      for (int i = 0; i < 8; i++)
        s->oam[i] = s->oam[o + i];
      s->oamaddr = 0;
    }
  } /* rendering starts with $2003 >= 8: 8 bytes of sprite memory are overwritten (Bubble Bobble) */
}

// ---- APU: length counters, frame counter, DMC
static const u8 LEN[32] = {10, 254, 20, 2,  40, 4,  80, 6,  160, 8,  60, 10, 14, 12, 26, 14,
                           12, 16,  24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};

static void apuSync(Nes *s, i32 t) {
  while (s->fcAt <= t) { // half frames: length counters
    if (s->fcMode) {
      s->fcAt += s->fcStep ? 14913 * 3 : (37281 - 14913) * 3;
    } else {
      if (s->fcStep && !s->fcInh) {
        s->irqAt = (s->irqLine ? s->irqAt : s->fcAt);
        s->irqLine |= 2;
        s->fcIrq = 1;
      }
      s->fcAt += s->fcStep ? 14914 * 3 : 14916 * 3;
    }
    s->fcStep ^= 1;
    for (int i = 0; i < 4; i++)
      if (s->len[i] && !s->halt[i])
        s->len[i]--;
  }
}

static const u8 WRC[256] = {
    28, 0,  0, 192, 0, 0, 24, 24, 4,  0,  0, 0,   0,  0,  48, 48, 0, 0, 0, 192, 0, 0, 48, 48,
    0,  0,  0, 96,  0, 0, 96, 96, 24, 0,  0, 192, 0,  0,  24, 24, 0, 0, 0, 0,   0, 0, 48, 48,
    0,  0,  0, 192, 0, 0, 48, 48, 0,  0,  0, 96,  0,  0,  96, 96, 0, 0, 0, 192, 0, 0, 24, 24,
    4,  0,  0, 0,   0, 0, 48, 48, 0,  0,  0, 192, 0,  0,  48, 48, 0, 0, 0, 96,  0, 0, 96, 96,
    0,  0,  0, 192, 0, 0, 24, 24, 0,  0,  0, 0,   0,  0,  48, 48, 0, 0, 0, 192, 0, 0, 48, 48,
    0,  0,  0, 96,  0, 0, 96, 96, 0,  32, 0, 32,  4,  4,  4,  4,  0, 0, 0, 0,   8, 8, 8,  8,
    0,  32, 0, 0,   8, 8, 8,  8,  0,  16, 0, 0,   16, 16, 16, 0,  0, 0, 0, 0,   0, 0, 0,  0,
    0,  0,  0, 0,   0, 0, 0,  0,  0,  0,  0, 0,   0,  0,  0,  0,  0, 0, 0, 0,   0, 0, 0,  0,
    0,  0,  0, 192, 0, 0, 24, 24, 0,  0,  0, 0,   0,  0,  48, 48, 0, 0, 0, 192, 0, 0, 48, 48,
    0,  0,  0, 96,  0, 0, 96, 96, 0,  0,  0, 192, 0,  0,  24, 24, 0, 0, 0, 0,   0, 0, 48, 48,
    0,  0,  0, 192, 0, 0, 48, 48, 0,  0,  0, 96,  0,  0,  96, 96};
// DMC: the output unit empties the sample buffer every 8 timer periods (dmcNext); the refill halts the CPU at
// its next read cycle for 3 or 4 cycles (alignment), 2 during sprite DMA
int cfgBV = 21; /* 21: DMC details as in BizHawk 2.11.1 (interrupts are decided in the first cycle of the
                   opcode fetch, halted or not; fill_glitch), 26: as in 2.6.3 */
#define BV21(s) (!(s)->qn && cfgBV == 21) /* the QuickNES profile keeps its own, older DMC rules */
int cfgDK = -1124, cfgDH = 3, cfgDS = 2, cfgDP3 = 0, cfgDSp = 0;

static inline i64 cycOf(const Nes *s, i32 t) {
  return (s->abs + t) / 3;
}

static i32
dmcTick(Nes *s, i32 t,
        i32 *hf = nullptr) { // called at instruction boundaries; the instruction opLast ran from opStart to t
  for (;;) {
    if (s->dmcFetch == INT32_MAX && s->dmcNext <= t) {
      const i32 at = s->dmcNext;
      if (!s->dmcBuf && !s->dmcLen) {
        s->dmcNext += ((t - at) / (s->dmcPer * 24) + 1) * (s->dmcPer * 24);
        s->dmcOn = 0;
        return t;
      }
      s->dmcNext += s->dmcPer * 24;
      if (s->dmcBuf) {
        s->dmcBuf = 0;
        if (s->dmcLen)
          s->dmcFetch = at + 3 * cfgDH;
      } else if (!s->dmcLen)
        s->dmcOn = 0;
      continue;
    }
    if (s->dmcFetch > t)
      return t;
    i32 h = s->dmcFetch;
    if (h < s->opStart)
      h = s->opStart;
    int cost;
    if (s->dmcLoop & 4) {
      s->dmcLoop &= 3;
      s->dmcFetch = INT32_MAX;
      if (h < t && (WRC[s->opLast] >> ((h - s->opStart) / 3) & 1))
        continue;
      if (hf && h == t)
        *hf = t;
      t += 3;
      continue;
    } /* 2.11.1: a sample stopped 1 or 2 cycles before the byte border halts a read for one cycle, nothing is
         fetched */
    if (t - s->opStart > 1200 && h < t && h - s->opStart >= 9) {
      const int k = (t - h) / 3;
      cost = k == 1 ? 3 : k == 3 ? 1 : 2;
    } else {
      while (h < t && (WRC[s->opLast] >> ((h - s->opStart) / 3) & 1))
        h += 3;
      cost = 3 + ((cycOf(s, h) + cfgDP3) & 1);
    }
    s->dmcFetch = INT32_MAX;
    const bool got = s->dmcLen;
    if (s->dmcLen) {
      s->dmcBuf = 1;
      s->dmcLen--;
    }
    if (s->dmcLoop & 2) {
      s->dmcLoop &= 1;
      s->dmcLen = 0;
    } else if (!s->dmcLen && s->dmcLoop) {
      s->dmcLen = s->dmcLenReg * 16 + 1;
      s->dmcSA = s->dmcAdr;
      s->dmcSL = s->dmcLenReg;
    }
    {
      const i32 e = h + 3 * cost;
      while (s->dmcNext + 3 * cfgDH < e - 3)
        s->dmcNext += s->dmcPer * 24;
      if (BV21(s) && got) {
        if (s->dmcNext + 3 * cfgDH == e)
          s->dmcNext += s->dmcPer * 24;
        else if (s->dmcNext + 3 * cfgDH == e + 6 && !s->dmcLen) {
          s->dmcFetch = e + 6;
          s->dmcLoop |= 4;
        }
      } /* fill_glitch of 2.11.1: border in the cycle right after the byte: buffer stays full, no new fetch */
    } /* the byte is there only at the end of the halt: a byte border before that finds the buffer empty and
         passes in silence */
    if (hf && h == t)
      *hf = t;
    t += 3 * cost;
  }
}

/* strobe bit 1: the pads of this strobe are already taken. BizHawk (SubNESHawk) takes one movie line per
 * falling edge; reads while the strobe is high see that same line, so they must not take one each */

static void latch(Nes *s) {
  if (s->strobe & 2) {
    if (s->pollq && s->polli) {
      const u16 v = s->polli - 1 < s->polln ? s->pollq[s->polli - 1] : 0;
      s->pad[0] = v;
      s->pad[1] = v >> 8;
    } /* a new frame() has overwritten pad[] */
    s->latch_[0] = s->pad[0];
    s->latch_[1] = s->pad[1];
    s->padPos[0] = s->padPos[1] = 0;
    return;
  }
  s->polls++;
  if (s->onPoll)
    s->onPoll(*s, 0);
  if (s->pollq) {
    u16 v = s->polli < s->polln ? s->pollq[s->polli] : 0;
    s->polli++;
    s->pad[0] = v;
    s->pad[1] = v >> 8;
  }
  s->latch_[0] = s->pad[0];
  s->latch_[1] = s->pad[1];
  s->padPos[0] = s->padPos[1] = 0;
  if (s->stopOnPoll) {
    s->stop = 1;
    s->relatch = 1;
    s->ev = INT32_MIN;
  }
}

extern "C" u32 nes_rd(Nes *s, u32 q, i32 t) {
  u32 bus = q >> 24 ? (q >> 16) & 0xFF : q >> 8;
  q &= 0xFFFF;
  if (q < 0x4000) {
    if (t >= s->ev)
      catchUp(s, t);
    switch (q & 7) {
    case 2: {
      if (!s->vblClr) {
        u8 r = (s->stat & 0xE0) | (s->ob & 0x1F);
        const i32 d = t - s->fst;
        if (d <= 2) {
          s->w = 0;
          return s->ob = r & 0x7F;
        }
        s->nmiPend = d < 6 ? 0 : s->nmiPend;
        if (d == 3)
          r &= 0x7F;
        s->stat &= 0x7F;
        s->w = 0;
        return s->ob = r;
      }
      ppuSync(s, t - s->fst + s->skip, true);
      ovSync(s, t - s->fst + s->skip);
      s->w = 0;
      return s->ob = (s->stat & 0xE0) | (s->ob & 0x1F);
    }
    case 4: {
      const i32 T = t - s->fst + s->skip;
      const int qq = T / LN;
      if (!ren(s) || T < 20 * LN || qq > 260)
        return s->ob = s->oam[s->oamaddr];
      int c = T - qq * LN + (-3);
      const int sl = qq - 20;
      if (c <= 64)
        return s->ob = 0xFF; // sprite memory reads as FF while the line buffer is cleared
      u8 so[32];
      memset(so, 0xFF, 32);
      u8 evR = 0xFF;
      if (sl) {
        int evI = 0, evC = 0, evM = 0, evW = 1, evO = 0;
        const int yp = sl - 1, H = s->ctrl & 0x20 ? 16 : 8, ce = c > 256 ? 256 : c;
        for (int k = 64; k < ce; k++) {
          if (evO >= 256) {
            evO = 0;
            evW = 0;
          }
          if (!(k & 1)) {
            evR = s->oam[(evO + evM) & 255];
            continue;
          }
          if (!evW) {
            evR = so[0];
            evO += 4;
            continue;
          }
          if (!evC && evI < 8)
            so[evI * 4] = evR;
          const bool in = !evC && yp >= evR && yp < evR + H;
          if (evI < 8) {
            if (in) {
              evC = 1;
              evM++;
            } else if (evC > 0 && evC < 4) {
              so[evI * 4 + evM] = evR;
              evM++;
              if (++evC == 4) {
                evO += 4;
                evI++;
                evM = evC = 0;
              }
            } else
              evO += 4;
          } else {
            if (in) {
              evC = 1;
              evM++;
            } else if (evC > 0 && evC < 4) {
              evM++;
              if (++evC == 4) {
                evO += 4;
                evI++;
                evM = evC = 0;
              }
            } else {
              evO += 4;
              if (evI == 8)
                evM = (evM + 1) & 3;
            }
            evR = so[0];
          }
        }
      }
      if (c <= 256)
        return s->ob = evR;
      if (c > 320)
        return s->ob = so[0];
      const int i = (c - 257) & 7, z = (c - 257) >> 3;
      return s->ob = so[z * 4 + (i < 3 ? i : 3)];
    }
    case 7: {
      {
        const i32 T0 = t - s->fst + s->skip;
        ppuSync(s, ren(s) && T0 >= 20 * LN && T0 < 261 * LN ? T0 + (-3) - 1 : T0);
      }
      u32 va = s->v & 0x3FFF;
      bool rn = false;
      {
        const i32 T = t - s->fst + s->skip;
        const int q = T / LN;
        if (ren(s) && T >= 20 * LN && q <= 260) {
          rn = true;
          const int c = T - q * LN + (-3); /* NESHawk: the fetch column moves inside the line */
          int ad = c <= 0 ? 2 : c <= 257 ? 2 + (c - 1) / 8 : c <= 328 ? 0 : c <= 336 ? 1 : 2;
          u32 x = (va & 31) + ad;
          if ((x >> 5) & 1)
            va ^= 0x400;
          x &= 31;
          va = (va & ~31u) | x;
        }
      }
      u8 r = s->rdbuf;
      if (va >= 0x3F00) {
        r = s->pal[va & 0x1F] | (s->ob & 0xC0);
        s->rdbuf = s->vram[nt(s, va)];
      } else
        s->rdbuf = va < 0x2000 ? chrR(s, va) : s->vram[nt(s, va)];
      s->v = rn ? incY(s->v) : (s->v + ((s->ctrl & 4) ? 32 : 1)) & 0x7FFF;
      return s->ob = r;
    }
    }
    return s->ob;
  }
  if (q >= 0x6000)
    return s->wram && s->wramOn ? s->wram[q & 0x1FFF] : bus;
  if (q == 0x4016 || q == 0x4017) {
    const int p = q & 1;
    if (s->strobe) {
      latch(s);
      s->strobe |= 2;
    }
    if (s->dmcFetch == t - 3 && !(s->dmcLoop & 4) ||
        (s->dmcFetch == INT32_MAX && s->dmcBuf && s->dmcLen &&
         s->dmcNext + 3 * cfgDH ==
             t - 3)) { /* the halted read is repeated: the pad shifts once more; 2.11.1: not if the sample
                          address ends like this port (the byte read then hits the pad too, no gap), the other
                          port shifts if it ends like that one; upper bits = sample byte */
      u32 a = 0xC000 + s->dmcSA * 64 + (s->dmcSL * 16 + 1 - s->dmcLen);
      if (a > 0xFFFF)
        a -= 0x8000;
      const int lo = BV21(s) ? a & 31 : 0;
      if (!s->strobe && lo != 0x16 + p)
        s->padPos[p]++;
      if (!s->strobe && lo == (0x16 + (p ^ 1)) && s->padPos[p ^ 1] < 8)
        s->padPos[p ^ 1]++;
      if (BV21(s))
        bus = s->pg[a >> 13][a & 0x1FFF];
    }
    const u8 r = s->padPos[p] < 8 ? (s->latch_[p] >> s->padPos[p]) & 1 : 1;
    if (s->padPos[p] < 8)
      s->padPos[p]++;
    return (bus & 0xE0) | r;
  }
  if (q == 0x4015) {
    apuSync(s, t);
    u8 r = bus & 0x20;
    for (int i = 0; i < 4; i++)
      if (s->len[i])
        r |= 1 << i;
    if (s->dmcLen)
      r |= 0x10;
    if (s->fcIrq)
      r |= 0x40;
    s->fcIrq = 0;
    s->irqLine &= ~2;
    return r;
  }
  return bus;
}

extern "C" i32 nes_wr(Nes *s, u32 q, u32 d, i32 t) {
  if (q >= 0x6000 && q < 0x8000) {
    if (s->wram && s->wramOn)
      s->wram[q & 0x1FFF] = d;
    return t;
  }
  if (t >= s->ev || s->rom->mapper == 4)
    catchUp(s, t);
  if (q < 0x4000) {
    s->ob = d;
    if (!(t - s->fst < 20 * LN)) {
      ppuSync(s, t - s->fst + s->skip);
      if ((q & 7) == 1 || (q & 7) == 4 || ((q & 7) == 0 && ((s->ctrl ^ d) & 0x20)))
        ovSync(s, t - s->fst + s->skip);
    }
    switch (q & 7) {
    case 0:
      if (!(s->ctrl & 0x80) && (d & 0x80) && (s->stat & 0x80)) {
        s->nmiPend = 1;
        s->nmiAt = s->qn ? t + cfgQT : t;
        s->ev = INT32_MIN;
      }
      if (s->rom->mapper == 4 && ((s->ctrl ^ d) & 0x38)) {
        auto o = [](u8 c) { return ((c & 0x18) == 0x10 && !(c & 0x20)) ? 64 : 0; };
        if (s->mmcNext != INT32_MAX) {
          s->mmcNext += o(d) - o(s->ctrl);
          s->ev = INT32_MIN;
        }
      }
      s->ctrl = d;
      s->tt = (s->tt & 0xF3FF) | ((d & 3) << 10);
      break;
    case 1:
      if (!s->qn && ren(s) && !(d & 0x18) && !(t - s->fst < 21 * LN) &&
          (t - s->fst + s->skip - 21 * LN) % LN > 63 && (t - s->fst + s->skip - 21 * LN) % LN < 256)
        s->oamaddr++; /* NESHawk: rendering switched off in the middle of a line */
      s->mask = d;
      if (s->rom->mapper == 4)
        s->ev = INT32_MIN;
      break;
    case 3:
      s->oamaddr = d;
      break;
    case 4:
      if (!s->qn && ren(s) && t - s->fst >= 20 * LN && t - s->fst < 261 * LN)
        break;
      s->oam[s->oamaddr++] = (s->oamaddr & 3) == 2 ? d & 0xE3 : d;
      break;
    case 5:
      if (!s->w) {
        s->tt = (s->tt & 0xFFE0) | (d >> 3);
        s->fx = d & 7;
      } else
        s->tt = (s->tt & 0x8C1F) | ((d & 7) << 12) | ((d & 0xF8) << 2);
      s->w ^= 1;
      break;
    case 6:
      if (!s->w)
        s->tt = (s->tt & 0xFF) | ((d & 0x3F) << 8);
      else {
        s->tt = (s->tt & 0xFF00) | d;
        s->v = s->tt;
      }
      s->w ^= 1;
      break;
    case 7: {
      const u32 va = s->v & 0x3FFF;
      if (va >= 0x3F00) {
        s->pal[va & 0x1F] = d & 0x3F;
        if (!(va & 3))
          s->pal[(va & 0x1F) ^ 0x10] = d & 0x3F;
      } else if (va >= 0x2000)
        s->vram[nt(s, va)] = d;
      else if (s->chrram)
        s->chrram[chrA(s, va) & 0x1FFF] = d;
      s->v = (s->v + ((s->ctrl & 4) ? 32 : 1)) & 0x7FFF;
    }
    }
    return t;
  }
  if (q >= 0x8000) {
    u8 *m = s->m;
    const int R = s->rom->mapper;
    switch (R) {
    case 0:
      return t;
    case 1:
      if (t == s->m1T)
        return t;
      s->m1T = t;
      if (d & 0x80) {
        m[0] = m[1] = 0;
        m[2] |= 12;
        mapSync(s);
        return t;
      }
      m[0] |= (d & 1) << m[1];
      if (++m[1] == 5) {
        m[2 + ((q >> 13) & 3)] = m[0];
        m[0] = m[1] = 0;
        mapSync(s);
      }
      return t;
    case 2:
    case 3:
    case 7:
      m[0] = d;
      mapSync(s);
      return t;
    case 4:
      switch (q & 0xE001) {
      case 0x8000:
        m[0] = d;
        mapSync(s);
        break;
      case 0x8001:
        m[1 + (m[0] & 7)] = d;
        mapSync(s);
        break;
      case 0xA000:
        if (!s->rom->four)
          s->mir = d & 1;
        break;
      case 0xA001:
        break;
      case 0xC000:
        s->irqLat = d;
        s->ev = INT32_MIN;
        break;
      case 0xC001:
        s->irqRe = 1;
        s->irqCnt = 0;
        s->ev = INT32_MIN;
        break;
      case 0xE000:
        s->irqEn = 0;
        s->irqLine &= ~1;
        break;
      case 0xE001:
        s->irqEn = 1;
        s->ev = INT32_MIN;
        break;
      }
      return t;
    }
  }
  switch (q) {
  case 0x4014: {
    if (s->vblClr)
      ovSync(s, t - s->fst + s->skip);
    const u32 b = d << 8;
    const u8 *src = b < 0x2000               ? s->ram + (b & 0x700)
                    : b >= 0x8000            ? s->pg[b >> 13] + (b & 0x1F00)
                    : b >= 0x6000 && s->wram ? s->wram + (b & 0x1F00)
                                             : nullptr;
    if (src) {
      const int o = s->oamaddr;
      memcpy(s->oam + o, src, 256 - o);
      if (o)
        memcpy(s->oam, src + 256 - o, o);
      s->ob = src[255];
      for (int i = 2; i < 256; i += 4)
        s->oam[i] &= 0xE3;
    }
    return t + 3 * (513 + (int)(((s->abs + t) / 3 + cfgDP) & (s->qn ^ 1)));
  }
  case 0x4016:
    if (s->strobe && !(d & 1))
      latch(s);
    s->strobe = d & 1 ? s->strobe | 1 : 0;
    if (s->strobe) {
      s->padPos[0] = s->padPos[1] = 0;
    }
    return t;
  case 0x4010: {
    const u16 old = s->dmcPer;
    if (s->dmcNext < t && !s->dmcOn)
      dmcTick(s, t);
    static const u16 P[16] = {428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54};
    s->dmcLoop = s->dmcLoop & 6 | (d >> 6) & 1;
    s->dmcPer = P[d & 15];
    const i32 E = s->qn ? 0 : 3 * cfgDH;
    if (s->dmcPer != old && s->dmcNext + E >= t) {
      const i32 k =
          (s->dmcNext + E - t) / (old * 3); /* timer steps after the write cycle, before the byte border */
      s->dmcNext += k * 3 * (s->dmcPer - old);
    }
    return t;
  }
  case 0x4012:
    s->dmcAdr = d;
    return t;
  case 0x4013:
    s->dmcLenReg = d;
    return t;
  case 0x4015:
    apuSync(s, t);
    s->en = d & 15;
    for (int i = 0; i < 4; i++)
      if (!(d >> i & 1))
        s->len[i] = 0;
    if (!s->dmcOn)
      dmcTick(s, t);
    if (!(d & 0x10)) {
      const int D = s->dmcNext + 3 * cfgDH - t;
      if (BV21(s) && s->dmcLen &&
          (s->dmcFetch != INT32_MAX && !(s->dmcLoop & 4) ||
           s->dmcFetch == INT32_MAX && s->dmcBuf && D >= 0 && D < 3)) {
        s->dmcLen = 1;
        s->dmcLoop |= 2;
      } /* the running fetch still gets its byte */ else {
        if (BV21(s) && s->dmcLen && s->dmcFetch == INT32_MAX && D >= 3 && D < 9) {
          s->dmcFetch = s->dmcNext + 3 * cfgDH;
          s->dmcLoop |= 4;
          s->ev = INT32_MIN;
        }
        s->dmcLen = 0;
      }
    } else if (!s->dmcLen) {
      s->dmcLen = s->dmcLenReg * 16 + 1;
      s->dmcSA = s->dmcAdr;
      s->dmcSL = s->dmcLenReg;
      s->dmcOn = 1;
      s->ev = INT32_MIN;
      if (!s->dmcBuf && s->dmcFetch == INT32_MAX)
        s->dmcFetch = t + 3 * (s->qn ? 1 + ((cycOf(s, t) + 1) & 1) : cfgDS + ((cycOf(s, t) + cfgDSp) & 1));
    }
    return t;
  case 0x4017:
    apuSync(s, t);
    s->fcMode = d >> 7;
    s->fcInh = (d >> 6) & 1;
    if (s->fcInh) {
      s->fcIrq = 0;
      s->irqLine &= ~2;
    }
    s->fcStep = 0;
    s->fcAt = t + (14913 + 3) * 3;
    if (s->fcMode)
      for (int i = 0; i < 4; i++)
        if (s->len[i] && !s->halt[i])
          s->len[i]--;
    s->ev = INT32_MIN;
    return t;
  case 0x4000:
  case 0x4004:
  case 0x400C:
    apuSync(s, t);
    s->halt[(q >> 2) & 3] = (d >> 5) & 1;
    return t;
  case 0x4008:
    apuSync(s, t);
    s->halt[2] = d >> 7;
    return t;
  case 0x4003:
  case 0x4007:
  case 0x400B:
  case 0x400F:
    apuSync(s, t);
    if (s->en >> ((q >> 2) & 3) & 1)
      s->len[(q >> 2) & 3] = LEN[d >> 3];
    return t;
  }
  return t;
}

static i32 nextEv(Nes *s) {
  i32 e = s->fst + FR - (s->skip ? 1 : 0) + 1;
  auto M = [&](i32 v) {
    if (v < e)
      e = v;
  };
  if (!s->vblClr)
    M(s->fst + (s->qn ? cfgQV : cfgV));
  if (!s->skDone)
    M(s->fst + SKD);
  if (s->mmcNext != INT32_MAX && s->irqEn && !(s->irqLine & 1) && ren(s))
    M(s->mmcNext + LN * ((s->irqCnt == 0 || s->irqRe)
                             ? (int)s->irqLat
                             : s->irqCnt - 1)); /* MMC3: only the line whose clock raises the interrupt */
  if (s->dmcOn) {
    M(s->dmcFetch == INT32_MAX ? s->dmcNext : s->dmcFetch);
  }
  const int P = s->qn ? -1 : POLL;
  if (s->nmiPend)
    M(s->nmiAt + (s->qn ? 0 : P));
  if (s->irqLine && !s->fi)
    M(s->irqAt + P);
  if (!s->fcInh)
    M(s->fcAt);
  return e;
}

// ---- wait loops: walk one round of the loop without side effects; if it comes back to the same registers,
// jump ahead
#include "spin.inc"

// ---- coverage for the translator
static inline void covHit(Nes *s, u32 pc, i32 t) {
  if (s->cov->tr)
    fprintf(s->cov->tr, "%u %04X: %lld\n", s->nframe, pc, (long long)((s->abs + t) / 3 + 1));
  if (pc >= 0x8000)
    s->cov->exec[(s->bank[(pc >> 13) & 3] * 4u + ((pc >> 13) & 3)) * 8192 + (pc & 0x1FFF)]++;
  else if (pc >= 0x6000 && s->wram) {
    const u32 o = pc & 0x1FFF;
    s->cov->exec[s->rom->prg8 * 32768u + o]++;
    for (u32 i = o; i < o + 3 && i < 8192; i++)
      s->cov->wcode[i] = s->wram[i];
  }
  s->cov->instr++;
}

static inline void covJump(Nes *s, u32 pc) {
  if (pc >= 0x8000)
    s->cov->jump[(s->bank[(pc >> 13) & 3] * 4u + ((pc >> 13) & 3)) * 8192 + (pc & 0x1FFF)]++;
  else if (pc >= 0x6000 && s->wram)
    s->cov->jump[s->rom->prg8 * 32768u + (pc & 0x1FFF)]++;
}

// ---- interpreter
#define CODE(P)                                                                                              \
  ({                                                                                                         \
    u32 p_ = (P);                                                                                            \
    LIKELY(p_ >= 0x6000) ? (u32)s->pg[p_ >> 13][p_ & 0x1FFF]                                                 \
    : p_ < 0x2000        ? (u32)s->ram[p_ & 0x7FF]                                                           \
                         : nes_rd(s, p_, t);                                                                 \
  })
static PN void slow(ARGS);
static PN void brk_(ARGS);
#define NEXT                                                                                                 \
  do {                                                                                                       \
    if (UNLIKELY(t >= s->ev))                                                                                \
      TAIL slow(PASS(pc));                                                                                   \
    STEP;                                                                                                    \
  } while (0)

namespace plain {
extern Fn *const OPS[256];
#define STEP                                                                                                 \
  do {                                                                                                       \
    s->opStart = t;                                                                                          \
    u32 op_ = CODE(pc);                                                                                      \
    s->opLast = op_;                                                                                         \
    pc = (pc + 1) & 0xFFFF;                                                                                  \
    TAIL OPS[op_](PASS(pc));                                                                                 \
  } while (0)
#define JUMP                                                                                                 \
  do {                                                                                                       \
    if (UNLIKELY(t >= s->ev)) {                                                                              \
      s->db = pc >> 8;                                                                                       \
      TAIL slow(PASS(pc));                                                                                   \
    }                                                                                                        \
    TAIL DISP(pc)(PASS(pc));                                                                                 \
  } while (0)
#include "ops.inc"
} // namespace plain

#undef STEP
#undef JUMP
// code that runs from open bus or PPU registers ($2000-$5FFF, or $6000-$7FFF without work RAM): every access
// leaves its byte on the bus, a fetch from nowhere returns the last one
#define OPENB(P) ((P) < 0x8000 && (P) >= 0x2000 && ((P) < 0x6000 || !s->wram))

namespace openb {
extern Fn *const OPS[256];
PN void go(ARGS);
#pragma push_macro("CODE")
#pragma push_macro("RD")
#pragma push_macro("RDX")
#pragma push_macro("WR")
#pragma push_macro("ZP")
#pragma push_macro("SZ")
#pragma push_macro("PUSH")
#pragma push_macro("POP")
#pragma push_macro("SPIN")
#undef CODE
#undef RD
#undef RDX
#undef WR
#undef ZP
#undef SZ
#undef PUSH
#undef POP
#undef SPIN
// address of the running opcode: every byte of an instruction is read one cycle after the one before
static thread_local u32 opPc;

static u32 busRd(Nes *s, u32 q, i32 t) {
  q &= 0xFFFF;
  if (q < 0x2000)
    return s->db = s->ram[q & 0x7FF];
  if (q >= 0x8000 || (q >= 0x6000 && s->wram))
    return s->db = s->pg[q >> 13][q & 0x1FFF];
  const u32 v = nes_rd(s, q | (u32)s->db << 16 | 1u << 24, t);
  if (q != 0x4015)
    s->db = v;
  return v;
}

#define CODE(P)   busRd(s, (P), s->opStart + 3 * (((P) - opPc) & 3))
#define RD(E)     busRd(s, (E), t)
#define RDX(E, B) busRd(s, (E), t)
#define ZP(E)     busRd(s, (E), t)
#define SZ(E, V)                                                                                             \
  do {                                                                                                       \
    const u32 v_ = (V);                                                                                      \
    s->ram[E] = v_;                                                                                          \
    s->db = v_;                                                                                              \
  } while (0)
#define WR(E, V)                                                                                             \
  do {                                                                                                       \
    const u32 e_ = (E), v_ = (V);                                                                            \
    if (e_ < 0x2000)                                                                                         \
      s->ram[e_ & 0x7FF] = v_;                                                                               \
    else                                                                                                     \
      t = nes_wr(s, e_, v_, t);                                                                              \
    s->db = v_;                                                                                              \
  } while (0)
#define PUSH(V)                                                                                              \
  do {                                                                                                       \
    const u32 v_ = (V);                                                                                      \
    s->ram[0x100 | sp] = v_;                                                                                 \
    s->db = v_;                                                                                              \
    sp = (sp - 1) & 0xFF;                                                                                    \
  } while (0)
#define POP()                                                                                                \
  ({                                                                                                         \
    sp = (sp + 1) & 0xFF;                                                                                    \
    (u32)(s->db = s->ram[0x100 | sp]);                                                                       \
  })
#define SPIN(N)                                                                                              \
  do {                                                                                                       \
  } while (0)
#define STEP TAIL go(PASS(pc))
#define JUMP NEXT
#include "ops.inc"

PN void go(ARGS) {
  if (!OPENB(pc))
    TAIL DISP(pc)(PASS(pc));
  if (UNLIKELY(s->cov != nullptr))
    covHit(s, pc, t);
  s->opStart = t;
  opPc = pc;
  const u32 op = CODE(pc);
  s->opLast = op;
  pc = (pc + 1) & 0xFFFF;
  if ((op & 0xF) == 8 || ((op & 0xF) == 10 && (op & 0x9F) != 0x82 && op != 0xA2) || op == 0x40 ||
      op == 0x60 || !op)
    (void)CODE(pc); /* one-byte opcodes read the next byte too */
  TAIL OPS[op](PASS(pc));
}

#pragma pop_macro("CODE")
#pragma pop_macro("RD")
#pragma pop_macro("RDX")
#pragma pop_macro("WR")
#pragma pop_macro("ZP")
#pragma pop_macro("SZ")
#pragma pop_macro("PUSH")
#pragma pop_macro("POP")
#pragma pop_macro("SPIN")
} // namespace openb

#undef STEP
#undef JUMP

namespace covn {
extern Fn *const OPS[256];
#define STEP                                                                                                 \
  do {                                                                                                       \
    covHit(s, pc, t);                                                                                        \
    s->opStart = t;                                                                                          \
    u32 op_ = CODE(pc);                                                                                      \
    s->opLast = op_;                                                                                         \
    pc = (pc + 1) & 0xFFFF;                                                                                  \
    TAIL OPS[op_](PASS(pc));                                                                                 \
  } while (0)
#define JUMP                                                                                                 \
  do {                                                                                                       \
    covJump(s, pc);                                                                                          \
    s->db = pc >> 8;                                                                                         \
    if (t < s->ev && OPENB(pc))                                                                              \
      TAIL openb::go(PASS(pc));                                                                              \
    NEXT;                                                                                                    \
  } while (0)
#include "ops.inc"
} // namespace covn

extern "C" PN void nes_interp(ARGS) {
  if (UNLIKELY(t >= s->ev)) {
    s->db = pc >> 8;
    TAIL slow(PASS(pc));
  }
  if (UNLIKELY(OPENB(pc))) {
    s->db = pc >> 8;
    TAIL openb::go(PASS(pc));
  }
  if (UNLIKELY(s->cov != nullptr)) {
    covHit(s, pc, t);
    u32 op = CODE(pc);
    s->opStart = t;
    s->opLast = op;
    pc = (pc + 1) & 0xFFFF;
    TAIL covn::OPS[op](PASS(pc));
  }
  u32 op = CODE(pc);
  s->opStart = t;
  s->opLast = op;
  pc = (pc + 1) & 0xFFFF;
  TAIL plain::OPS[op](PASS(pc));
}

// something is due: end of frame, interrupt, DMC fetch, a flag change
static PN void slow(ARGS) {
  s->spSig = 0;
  if (UNLIKELY(s->jam))
    t = s->fst + FR + 1 + (FR + 1 - t) % 3;
  catchUp(s, t);
  if (s->newFrame || s->stop) {
    s->pc = pc;
    s->a = a;
    s->x = x;
    s->y = y;
    s->sp = sp;
    s->nz = nz;
    s->fc = fc;
    s->fv = fv;
    s->t = t;
    return;
  }
  i32 hf = INT32_MIN;
  if (s->dmcOn) {
    const i32 t0 = t;
    t = dmcTick(s, t, s->qn ? nullptr : &hf);
    if (t != t0) {
      if (s->brT == t0)
        s->brT = t;
      if (s->fiT == t0)
        s->fiT = t;
      if (s->npT == t0)
        s->npT = t;
      if (!s->qn && hf == INT32_MIN) {
        catchUp(s, t); /* the halt can carry the end of the instruction over the frame border */
        if (s->newFrame) {
          s->pc = pc;
          s->a = a;
          s->x = x;
          s->y = y;
          s->sp = sp;
          s->nz = nz;
          s->fc = fc;
          s->fv = fv;
          s->t = t;
          return;
        }
      }
    }
  }
  if (!s->fcInh)
    apuSync(s, t);
  if (s->npT != t) {
    const bool br = s->brT == t, hd = hf != INT32_MIN;
    const i32 P_ = s->qn ? -1 : POLL + (br ? 3 : 0), T = t - P_;
    const bool n = s->nmiPend && s->nmiAt <= (s->qn ? t : hd && (br || BV21(s)) ? hf - P_ : T);
    if (n || (s->irqLine && s->irqAt <= (hd ? hf - P_ : T) &&
              !(s->fiT == t ? hd && !BV21(s) ? s->fiP && s->fi : s->fiP : s->fi))) {
      if (n)
        s->nmiPend = 0;
      s->opStart = t;
      s->opLast = 0;
      PUSH(pc >> 8);
      PUSH(pc & 0xFF);
      {
        u32 p = GETP(0);
        PUSH(p);
      }
      s->fi = 1;
      t += 12;
      u32 vec = n ? 0xFFFA : 0xFFFE;
      if (!n) {
        catchUp(s, t);
        if (s->nmiPend && s->nmiAt <= t) {
          s->nmiPend = 0;
          vec = 0xFFFA;
        }
      }
      pc = s->pg[7][vec & 0x1FFF] | s->pg[7][(vec & 0x1FFF) + 1] << 8;
      t += 9;
      if (s->dmcOn)
        t = dmcTick(s, t);
    }
  }
  s->npT = INT32_MIN;
  s->ev = nextEv(s);
  if (UNLIKELY(OPENB(pc)))
    TAIL openb::go(PASS(pc));
  if (s->cov) {
    covJump(s, pc);
    covHit(s, pc, t);
    u32 op = CODE(pc);
    s->opStart = t;
    s->opLast = op;
    pc = (pc + 1) & 0xFFFF;
    TAIL covn::OPS[op](PASS(pc));
  }
  u32 op = CODE(pc);
  s->opStart = t;
  s->opLast = op;
  pc = (pc + 1) & 0xFFFF;
  TAIL plain::OPS[op](PASS(pc));
}

static PN void brk_(ARGS) {
  PUSH(pc >> 8);
  PUSH(pc & 0xFF);
  {
    u32 p = GETP(0x10);
    PUSH(p);
  }
  s->fi = 1;
  t += 12;
  u32 vec = 0xFFFE;
  catchUp(s, t);
  if (s->nmiPend && s->nmiAt <= t) {
    s->nmiPend = 0;
    vec = 0xFFFA;
  }
  pc = s->pg[7][vec & 0x1FFF] | s->pg[7][(vec & 0x1FFF) + 1] << 8;
  t += 9;
  s->npT = t;
  s->ev = INT32_MIN;
  TAIL slow(PASS(pc));
}

void Nes::run() {
  newFrame = 0;
  stop = 0;
  ev = INT32_MIN;
  if (relatch) {
    relatch = 0;
    latch_[0] = pad[0];
    latch_[1] = pad[1];
  }
  {
    Nes *s = this;
    if (OPENB(pc))
      slow(this, pc, a, x, y, sp, nz, fc, fv, t);
    else
      nes_interp(this, pc, a, x, y, sp, nz, fc, fv, t);
  }
  if (newFrame) {
    const i32 d = fst;
    fst = 0;
    abs += d;
    t -= d;
    auto R = [&](i32 &q) { q = q < -1000000 ? -1000000 : q - d; };
    R(nmiAt);
    R(irqAt);
    R(brT);
    R(fiT);
    R(npT);
    R(opStart);
    R(m1T);
    if (mmcNext != INT32_MAX)
      mmcNext -= d;
    dmcNext -= d;
    if (dmcFetch != INT32_MAX)
      dmcFetch -= d;
    if (!dmcOn && dmcNext < -1000000) {
      const i32 P = dmcPer * 24;
      dmcNext += (-dmcNext / P) * P;
    }
    fcAt -= d;
    if (fcAt < 0 && fcInh)
      apuSync(this, 0);
  }
}

int Nes::toPoll() {
  stopOnPoll = 1;
  run();
  stopOnPoll = 0;
  return stop && !newFrame;
}

void Nes::reset() {
  if (rom->mapper == 1) {
    m[0] = m[1] = 0;
    m[2] |= 12;
    mapSync(this);
  }
  ctrl = 0;
  if (t <= 36)
    t = t > 0 ? (t - 1) % 3 + 1 : 3; /* the instruction is cut at the frame border; mask stays: NESHawk goes
                                        on rendering until $2001 is written */
  w = 0;
  fx = 0;
  tt = 0;
  rdbuf = 0;
  en = 0;
  memset(len, 0, 4);
  dmcLen = 0;
  fcIrq = 0;
  irqLine = 0;
  nmiPend = 0;
  pc = pg[7][0x1FFC] | pg[7][0x1FFD] << 8;
  sp = (sp - 3) & 0xFF;
  fi = 1;
  jam = 0;
  odd = 1;
  stat = 0;
  vblClr = 0;
  skDone = 1; /* the dead frame never loses a dot */
  skip = 0;
  pl = 0;
  t += 21 + 7165;
  abs -= 7165;
  nmiAt = irqAt = -1000000;
  dmcFetch = INT32_MAX;
  dmcNext += 7165;
  dmcBuf = 0;
  fcAt = t + 14913 * 3;
  fcStep = 0;
  fcMode = 0;
  setLines(this);
}

void Nes::power() {
  State &z = *this;
  memset((void *)&z, 0, rom->stateSize);
  wram = rom->wram ? opt : nullptr;
  chrram = rom->chrRam ? opt + (rom->wram ? 0x2000 : 0) : nullptr;
  pg[0] = pg[1] = pg[2] = ram;
  pg[3] = wram ? wram : openPg;
  for (auto &q : disp)
    q = stubTab;
  for (int i = 0; i < 0x800; i++)
    ram[i] = (i & 4) ? 0xFF : 0;
  sp = 0xFD;
  fi = 1;
  nz = 1;
  fiP = 1;
  odd = 1;
  wramOn = 1;
  nmiAt = irqAt = brT = fiT = npT = opStart = m1T = -1000000;
  dmcPer = 428;
  fcInh = 0;
  fcStep = 0;
  mir = rom->vert ? 0 : 1;
  if (rom->four)
    mir = 0;
  {
    static const u8 P[32] = {0x09, 0x01, 0x00, 0x01, 0x00, 0x02, 0x02, 0x0D, 0x08, 0x10, 0x08,
                             0x24, 0x00, 0x00, 0x04, 0x2C, 0x09, 0x01, 0x34, 0x03, 0x00, 0x04,
                             0x00, 0x14, 0x08, 0x3A, 0x00, 0x02, 0x00, 0x20, 0x2C, 0x08};
    memcpy(pal, P, 32);
  }
  if (rom->mapper == 1)
    m[2] = 12;
  if (rom->mapper == 4) {
    static const u8 i4[8] = {0, 2, 4, 5, 6, 7, 0, 1};
    memcpy(m + 1, i4, 8);
  }
  mapSync(this);
  pc = pg[7][0x1FFC] | pg[7][0x1FFD] << 8;
  qn = rom->quicknes > 0;
  const bool q2 = rom->quicknes > 1;
  if (qn) {
    odd = q2;
    memset(ram, 0xFF, 0x800);
    ram[8] = 0xF7;
    ram[9] = 0xEF;
    ram[10] = 0xDF;
    ram[15] = 0xBF;
  }
  const i32 fs = q2 ? cfgQP : 21 * LN + (qn ? 4 : cfgPO);
  t = q2 ? fs : 21 + fs;
  if (q2)
    stat = 0x80;
  abs = -fs;
  fcAt = t + 14913 * 3;
  dmcNext = fs + 3 * (428 * 4 + (rom->quicknes ? -2 : cfgDK));
  dmcFetch = INT32_MAX;
  nframe = 0;
  pl = 0;
  setLines(this);
}
} // namespace nes
