// 128-bit state hash (AES-NI) with a per-game mask, packed states (only the 64-byte blocks that differ from a
// reference)
#pragma once
#include "nes.h"

namespace nes {
struct Mask {
  alignas(64) u8 keep[0x800];
  bool oam = false, vram = false, pal = false, wram = true, cpu = false,
       time = false; // what counts for "same state"

  Mask() { memset(keep, 0xFF, sizeof keep); }

  Mask &ignore(int a, int n = 1) {
    memset(keep + a, 0, n);
    return *this;
  } // bytes that do not matter (frame counters, sound, score ...)

  Mask &only(std::initializer_list<std::pair<int, int>> l) {
    memset(keep, 0, sizeof keep);
    for (auto &p : l)
      memset(keep + p.first, 0xFF, p.second);
    return *this;
  }
};

struct H128 {
  u64 a, b;

  bool operator==(const H128 &o) const { return a == o.a && b == o.b; }
};

struct Hasher {
  __m128i s[4];

  Hasher() {
    for (int i = 0; i < 4; i++)
      s[i] = _mm_set_epi64x(0x9E3779B97F4A7C15ull * (i + 1), 0xC2B2AE3D27D4EB4Full ^ i);
  }

  inline void blk(const u8 *p, const u8 *k) {
    for (int i = 0; i < 4; i++)
      s[i] = _mm_aesenc_si128(s[i], _mm_and_si128(_mm_load_si128((const __m128i *)(p + i * 16)),
                                                  _mm_load_si128((const __m128i *)(k + i * 16))));
  }

  inline void blk(const u8 *p) {
    for (int i = 0; i < 4; i++)
      s[i] = _mm_aesenc_si128(s[i], _mm_load_si128((const __m128i *)(p + i * 16)));
  }

  H128 end() {
    __m128i r = _mm_aesenc_si128(_mm_aesenc_si128(s[0], s[1]), _mm_aesenc_si128(s[2], s[3]));
    for (int i = 0; i < 3; i++)
      r = _mm_aesenc_si128(r, s[i]);
    return {(u64)_mm_cvtsi128_si64(r), (u64)_mm_extract_epi64(r, 1)};
  }
};

// The dead part of the stack (below SP) never counts. Not in the hash unless asked for: CPU registers (cpu)
// and the PPU/CPU phase (time): between frames most games sit in a wait loop.
inline H128 hash(const Nes &n, const Mask &m) {
  Hasher h;
  alignas(64) u8 k[64], r[64] = {0};
  for (int i = 0; i < 0x800; i += 64) {
    if (i >= 0x100 && i < 0x200 && n.sp >= (i & 0xFF)) {
      const int d = n.sp - (i & 0xFF) + 1;
      if (d >= 64)
        continue;
      memcpy(k, m.keep + i, 64);
      memset(k, 0, d);
      h.blk(n.ram + i, k);
    } else
      h.blk(n.ram + i, m.keep + i);
  }
  if (m.wram && n.wram)
    for (int i = 0; i < 0x2000; i += 64)
      h.blk(n.wram + i);
  if (m.oam)
    for (int i = 0; i < 256; i += 64)
      h.blk(n.oam + i);
  if (m.vram)
    for (int i = 0; i < 0x800; i += 64)
      h.blk(n.vram + i);
  if (m.pal)
    h.blk(n.pal);
  r[0] = n.sp;
  memcpy(r + 1, n.m, 12);
  memcpy(r + 13, n.bank, 4);
  r[17] = n.ctrl;
  r[18] = n.mask;
  r[19] = n.w;
  r[20] = n.jam;
  r[21] = n.mir;
  r[22] = n.nmiPend;
  r[23] = n.dmcOn;
  memcpy(r + 24, &n.dmcLen, 2);
  r[26] = n.irqEn;
  r[27] = n.irqLat;
  if (m.cpu) {
    memcpy(r + 28, &n.pc, 2);
    r[30] = n.a;
    r[31] = n.x;
    r[32] = n.y;
    r[33] = n.fc | n.fv << 1 | n.fi << 2 | (!(n.nz & 0xFF)) << 3 | ((n.nz & 0x8080) != 0) << 4;
  }
  if (m.time) {
    memcpy(r + 36, &n.t, 4);
    r[40] = n.odd;
    r[41] = (n.abs / 3) & 1;
  }
  h.blk(r);
  return h.end();
}

// packed state: bitmap of 64-byte blocks that differ from ref + those blocks. Returns bytes written (at most
// size+64)
inline size_t pack(u8 *out, const State &s, const State &ref, size_t size) {
  const int nb = size / 64, nw = (nb + 63) / 64;
  u64 *bm = (u64 *)out;
  memset(bm, 0, nw * 8);
  u8 *o = out + nw * 8;
  const u8 *a = (const u8 *)&s, *b = (const u8 *)&ref;
  for (int i = 0; i < nb; i++) {
    const __m256i d =
        _mm256_or_si256(_mm256_xor_si256(_mm256_load_si256((const __m256i *)(a + i * 64)),
                                         _mm256_load_si256((const __m256i *)(b + i * 64))),
                        _mm256_xor_si256(_mm256_load_si256((const __m256i *)(a + i * 64 + 32)),
                                         _mm256_load_si256((const __m256i *)(b + i * 64 + 32))));
    if (!_mm256_testz_si256(d, d)) {
      bm[i >> 6] |= 1ull << (i & 63);
      memcpy(o, a + i * 64, 64);
      o += 64;
    }
  }
  return o - out;
}

inline size_t packedSize(const u8 *in, size_t size) {
  const int nw = (size / 64 + 63) / 64;
  const u64 *bm = (const u64 *)in;
  size_t k = nw * 8;
  for (int i = 0; i < nw; i++)
    k += 64 * __builtin_popcountll(bm[i]);
  return k;
}

inline void unpack(State &s, const u8 *in, const State &ref, size_t size) {
  const int nb = size / 64, nw = (nb + 63) / 64;
  const u64 *bm = (const u64 *)in;
  const u8 *q = in + nw * 8;
  Nes::copy(&s, &ref, size);
  for (int w = 0; w < nw; w++)
    for (u64 b = bm[w]; b; b &= b - 1) {
      memcpy((u8 *)&s + (w * 64 + __builtin_ctzll(b)) * 64, q, 64);
      q += 64;
    }
}

inline void loadPacked(Nes &n, const u8 *in, const State &ref) {
  unpack((State &)n, in, ref, n.size());
  n.changed();
} // straight into the machine
} // namespace nes
