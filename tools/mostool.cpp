// Small helpers behind the "mos" command. Every command plays a run (.inp) from power-on.
#include "../core/hash.h"
#include "../core/search.h"
#include <cmath>
#include <ctime>
using namespace nes;

struct Line {
  int p1, p2;
  bool reset;
};

static std::vector<Line> readRun(const char *path) {
  std::vector<Line> v;
  FILE *f = fopen(path, "r");
  if (!f) {
    perror(path);
    exit(1);
  }
  char l[128];
  while (fgets(l, sizeof l, f)) {
    if (l[0] == '#' || l[0] == '\n')
      continue;
    int x = 0, y = 0;
    char k = 0;
    sscanf(l, "%x %x %c", &x, &y, &k);
    v.push_back({x, y, k == 'R'});
  }
  fclose(f);
  return v;
}

// a reset in the movie line of frame f acts at the start of frame f + 1
static void play(Nes &n, const std::vector<Line> &in, size_t f) {
  if (f > 0 && f - 1 < in.size() && in[f - 1].reset)
    n.reset();
  if (f < in.size())
    n.frame(in[f].p1, in[f].p2);
  else
    n.frame(0, 0);
}

static double cpuTime() {
  timespec q;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &q);
  return q.tv_sec + q.tv_nsec * 1e-9;
}

// ---- watch: print addresses whenever one of them changes
static int watch(const Rom &r, int c, char **v) {
  auto in = readRun(v[0]);
  std::vector<int> adr, last;
  int every = 0;
  for (int i = 1; i < c; i++)
    if (!strncmp(v[i], "every=", 6))
      every = atoi(v[i] + 6);
    else
      adr.push_back(strtol(v[i], nullptr, 16));
  last.assign(adr.size(), -1);
  Nes n(r);
  for (size_t f = 0; f < in.size(); f++) {
    play(n, in, f);
    bool show = every && f % every == 0;
    for (size_t i = 0; i < adr.size(); i++) {
      const int x = n.peek(adr[i]);
      if (x != last[i] && !every)
        show = true;
      last[i] = x;
    }
    if (!show)
      continue;
    printf("frame %zu  input %02x %02x ", f + 1, in[f].p1, in[f].p2);
    for (size_t i = 0; i < adr.size(); i++)
      printf("  $%04X=%02X", adr[i], last[i]);
    puts("");
  }
  return 0;
}

// ---- find: which RAM addresses behave like that between two frames?
static int find(const Rom &r, int c, char **v) {
  if (c < 4) {
    fprintf(stderr, "find RUN FROM TO up|down|same|change [min]\n");
    return 1;
  }
  auto in = readRun(v[0]);
  const int from = atoi(v[1]), to = atoi(v[2]), least = c > 4 ? atoi(v[4]) : 1;
  const std::string how = v[3];
  if (how != "up" && how != "down" && how != "same" && how != "change") {
    fprintf(stderr, "find: use up, down, same or change\n");
    return 1;
  }
  Nes n(r);
  u8 prev[2048], first[2048];
  int up[2048] = {0}, down[2048] = {0};
  for (int f = 0; f < to; f++) {
    play(n, in, f);
    if (f + 1 == from)
      memcpy(first, n.ram, 2048);
    if (f + 1 > from)
      for (int a = 0; a < 2048; a++) {
        const int d = (signed char)(n.ram[a] - prev[a]);
        up[a] += d > 0;
        down[a] += d < 0;
      }
    memcpy(prev, n.ram, 2048);
  }
  int shown = 0;
  for (int a = 0; a < 2048; a++) {
    const bool ok = how == "up"     ? up[a] >= least && !down[a]
                    : how == "down" ? down[a] >= least && !up[a]
                    : how == "same" ? !up[a] && !down[a]
                                    : up[a] + down[a] >= least;
    if (ok && ++shown <= 200)
      printf("$%04X  %02X -> %02X   rises %d, falls %d\n", a, first[a], prev[a], up[a], down[a]);
  }
  printf("%d addresses%s\n", shown, shown > 200 ? " (first 200 shown)" : "");
  return 0;
}

// ---- ram: write the work RAM after every frame, 2048 bytes each
static int dumpRam(const Rom &r, int c, char **v) {
  auto in = readRun(v[0]);
  const size_t frames = c > 2 ? atoi(v[2]) : in.size();
  FILE *f = fopen(v[1], "wb");
  if (!f) {
    perror(v[1]);
    return 1;
  }
  Nes n(r);
  for (size_t i = 0; i < frames; i++) {
    play(n, in, i);
    fwrite(n.ram, 1, 2048, f);
  }
  fclose(f);
  printf("%zu frames written\n", frames);
  return 0;
}

// ---- compare: our RAM against a dump from another emulator (tools/dump_ram.lua).
// BizHawk ends a frame at an exact moment, often in the middle of an instruction; we finish the instruction.
// Up to 3 different bytes that are equal again soon are such a "cut" frame. Everything else is a real error.
static int compare(const Rom &r, int, char **v) {
  auto in = readRun(v[0]);
  FILE *f = fopen(v[1], "rb");
  if (!f) {
    perror(v[1]);
    return 1;
  }
  Nes n(r);
  u8 other[2048];
  static int since[2048]; // for how many frames in a row is this byte different?
  size_t i = 0, cut = 0, wrong = 0;
  for (; fread(other, 1, 2048, f) == 2048; i++) {
    play(n, in, i);
    int bytes = 0;
    bool real = false;
    for (int a = 0; a < 2048; a++) {
      since[a] = other[a] == n.ram[a] ? 0 : since[a] + 1;
      bytes += since[a] > 0;
      real |= since[a] >= 40;
    }
    real |= bytes > 3;
    cut += bytes && !real;
    wrong += real;
    if (real && wrong <= 5) {
      printf("frame %zu is different:", i + 1);
      int k = 0;
      for (int a = 0; a < 2048; a++)
        if (since[a] && k++ < 6)
          printf("  $%04X ours %02X other %02X", a, n.ram[a], other[a]);
      printf(k > 6 ? "  and %d more\n" : "\n", k - 6);
    }
  }
  fclose(f);
  printf("%s: %zu frames, %zu equal, %zu cut in the middle of an instruction, %zu wrong\n",
         wrong || !i ? "DIFFERENT" : "SAME", i, i - cut - wrong, cut, wrong);
  return wrong || !i;
}

// ---- check: the interpreter and the fast version must agree in every byte of every frame
static int check(const Rom &r, int, char **v) {
  auto in = readRun(v[0]);
  Nes a(r), b(r);
  b.setAot(false);
  alignas(64) static State mid;
  Nes w(r);
  for (size_t f = 0; f < in.size(); f++) {
    play(a, in, f);
    play(b, in, f);
    if (f > 0 && in[f - 1].reset)
      w.reset();
    if (w.toPoll()) { // the way the search does it: save where the pads are read, then finish the frame
      w.save(mid);
      w.finish(in[f].p1 ^ 0xFF, in[f].p2);
      w.load(mid);
      w.finish(in[f].p1, in[f].p2);
    } // otherwise the pads were not read and the frame is complete
    if (memcmp(a.ram, b.ram, 2048) || memcmp(a.ram, w.ram, 2048)) {
      printf("NOT EQUAL at frame %zu\n", f + 1);
      return 1;
    }
  }
  printf("%zu frames, %s\n", in.size(),
         r.hasAot ? "normal = fast = split at the pad read"
                  : "normal = split at the pad read (no fast version)");
  return 0;
}

// ---- bench
static int bench(const Rom &r, int, char **v) {
  auto in = readRun(v[0]);
  Nes n(r);
  auto fps = [&](bool fast) {
    n.setAot(fast);
    size_t frames = 0;
    const double t = cpuTime();
    do {
      n.power();
      for (size_t f = 0; f < in.size(); f++)
        play(n, in, f);
      frames += in.size();
    } while (cpuTime() - t < 1.0);
    return frames / (cpuTime() - t);
  };
  if (r.hasAot)
    printf("fast version  %8.0f frames per second and thread\n", fps(true));
  printf("normal        %8.0f frames per second and thread\n", fps(false));
  printf("one state     %8zu bytes\n", n.size());
  return 0;
}

// ---- profile: which code runs? (input for translate.py)
static int profile(const char *rom, int c, char **v) {
  Rom r;
  if (!r.load(rom, false))
    return 1;
  Cov cv(r);
  for (int k = 1; k < c; k++) {
    Nes n(r);
    n.cov = &cv;
    int frames = 0, seed = 1;
    if (sscanf(v[k], "random:%d:%d", &frames, &seed) >= 1) {
      srand(seed);
      int p = 0;
      for (int i = 0; i < frames; i++) {
        if (rand() % 12 == 0)
          p = rand() & rand() & 0xFF;
        if (i % 200 < 4)
          p = START;
        n.frame(p, 0);
      }
      continue;
    }
    auto in = readRun(v[k]);
    for (size_t f = 0; f < std::min<size_t>(in.size(), 60000); f++)
      play(n, in, f);
  }
  FILE *f = fopen(v[0], "wb");
  if (!f) {
    perror(v[0]);
    return 1;
  }
  const u32 h[4] = {r.crc, (u32)r.prg8, (u32)r.mapper, (u32)r.wram};
  fwrite(h, 4, 4, f);
  fwrite(cv.exec.data(), 4, cv.exec.size(), f);
  fwrite(cv.jump.data(), 4, cv.jump.size(), f);
  fwrite(cv.wcode.data(), 1, 8192, f);
  fclose(f);
  return 0;
}

// ---- picture: drawn from the state at the end of the frame, one scroll position for the whole screen.
// Good enough to see where you are. Status bars and other tricks in the middle of a frame are not shown.
static u32 colour(int c) {
  static u32 table[64];
  if (!table[1])
    for (int i = 0; i < 64; i++) { // decode the NTSC signal of the picture chip
      const int hue = i & 15, lum = i >> 4;
      static const double lo[4] = {0.350, 0.518, 0.962, 1.550}, hi[4] = {1.094, 1.506, 1.962, 1.962};
      const double L = hue > 13 ? lo[1] : hue == 13 ? lo[lum] : lo[lum], H = hue > 13 ? lo[1] : hi[lum];
      double y = 0, ci = 0, q = 0;
      for (int p = 0; p < 12; p++) {
        double s = hue == 0 ? H : hue >= 13 ? L : ((hue + p + 8) % 12 < 6 ? H : L);
        s = (s - 0.518) / (1.962 - 0.518) / 12;
        y += s;
        ci += s * cos(M_PI * p / 6) * 1.7;
        q += s * sin(M_PI * p / 6) * 1.7;
      }
      auto to8 = [](double x) { return (u32)(255 * std::min(1.0, std::max(0.0, x < 0 ? 0 : pow(x, 1.1)))); };
      table[i] = to8(y + 0.946882 * ci + 0.623557 * q) << 16 | to8(y - 0.274788 * ci - 0.635691 * q) << 8 |
                 to8(y - 1.108545 * ci + 1.709007 * q);
    }
  return table[c & 63];
}

static void draw(const Nes &n, u8 *rgb) {
  auto pattern = [&](u32 a) -> u8 {
    const u32 k = n.chr[a >> 10] * 0x400u + (a & 0x3FF);
    return n.chrram ? n.chrram[k & 0x1FFF] : n.rom->chr[k];
  };
  auto vram = [&](u32 a) -> u8 {
    a &= 0xFFF;
    switch (n.mir) {
    case 0:
      return n.vram[a & 0x7FF];
    case 1:
      return n.vram[((a >> 1) & 0x400) | (a & 0x3FF)];
    case 2:
      return n.vram[a & 0x3FF];
    }
    return n.vram[0x400 | (a & 0x3FF)];
  };
  const int sx = (n.tt & 31) * 8 + n.fx + ((n.tt >> 10) & 1) * 256;
  const int sy = ((n.tt >> 5) & 31) * 8 + ((n.tt >> 12) & 7) + ((n.tt >> 11) & 1) * 240;
  for (int y = 0; y < 240; y++) {
    u8 pix[256], opaque[256] = {0};
    for (int x = 0; x < 256; x++) {
      const int X = (x + sx) & 511, Y = (y + sy) % 480;
      const u32 base = (X >> 8) * 0x400 + (Y / 240) * 0x800, cx = (X & 255) >> 3, cy = Y % 240 / 8;
      const u32 tile = vram(base + cy * 32 + cx), at = vram(base + 0x3C0 + (cy >> 2) * 8 + (cx >> 2));
      const u32 a = ((n.ctrl & 0x10) ? 0x1000 : 0) + tile * 16 + (Y % 240 & 7), bit = 7 - (X & 7);
      const int c = (n.mask & 8) ? ((pattern(a) >> bit) & 1) | ((pattern(a + 8) >> bit) & 1) << 1 : 0;
      const int group = (at >> ((cy & 2) << 1 | (cx & 2))) & 3;
      pix[x] = n.pal[c ? group * 4 + c : 0];
      opaque[x] = c != 0;
    }
    const int h = (n.ctrl & 0x20) ? 16 : 8;
    if (n.mask & 0x10)
      for (int s = 63; s >= 0; s--) {
        const u8 *o = n.oam + s * 4;
        int row = y - 1 - o[0];
        if (row < 0 || row >= h)
          continue;
        if (o[2] & 0x80)
          row = h - 1 - row;
        u32 a = h == 16 ? (o[1] & 1) * 0x1000 + (o[1] & ~1) * 16 + (row & 7) + (row & 8) * 2
                        : ((n.ctrl & 8) ? 0x1000 : 0) + o[1] * 16 + row;
        for (int i = 0; i < 8 && o[3] + i < 256; i++) {
          const int bit = (o[2] & 0x40) ? i : 7 - i;
          const int c = ((pattern(a) >> bit) & 1) | ((pattern(a + 8) >> bit) & 1) << 1;
          if (c && !((o[2] & 0x20) && opaque[o[3] + i]))
            pix[o[3] + i] = n.pal[16 + (o[2] & 3) * 4 + c];
        }
      }
    for (int x = 0; x < 256; x++) {
      const u32 c = colour(pix[x]);
      *rgb++ = c >> 16;
      *rgb++ = c >> 8;
      *rgb++ = c;
    }
  }
}

// frames RUN FROM TO: raw RGB pictures, 256 x 240, to standard output
static int frames(const Rom &r, int c, char **v) {
  auto in = readRun(v[0]);
  const int from = c > 1 ? atoi(v[1]) : 1, to = c > 2 ? atoi(v[2]) : (int)in.size();
  std::vector<u8> rgb(256 * 240 * 3);
  Nes n(r);
  for (int f = 0; f < to; f++) {
    play(n, in, f);
    if (f + 1 < from)
      continue;
    draw(n, rgb.data());
    if (fwrite(rgb.data(), 1, rgb.size(), stdout) != rgb.size())
      return 1;
  }
  return 0;
}

int main(int c, char **v) {
  if (c < 4) {
    fprintf(stderr, "mostool watch|find|ram|compare|check|bench|profile|frames ROM RUN ...\n");
    return 1;
  }
  const std::string cmd = v[1];
  if (cmd == "profile")
    return profile(v[2], c - 3, v + 3);
  static Rom r;
  if (!r.load(v[2]))
    return 1;
  c -= 3;
  v += 3;
  if (cmd == "watch")
    return watch(r, c, v);
  if (cmd == "find")
    return find(r, c, v);
  if (cmd == "ram" && c > 1)
    return dumpRam(r, c, v);
  if (cmd == "compare" && c > 1)
    return compare(r, c, v);
  if (cmd == "check")
    return check(r, c, v);
  if (cmd == "bench")
    return bench(r, c, v);
  if (cmd == "frames")
    return frames(r, c, v);
  fprintf(stderr, "unknown command or not enough arguments: %s\n", cmd.c_str());
  return 1;
}
