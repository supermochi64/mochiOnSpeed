// Waiting loops that stir a random number until the next interrupt, done with arithmetic instead of
// instructions (called at the loop head by translated code). At least one normal round is left before the
// next event, so registers, flags, scratch bytes and stack leftovers come out exact.
#pragma once

namespace nes {
// Nintendo's shift register: c = bit1(z) ^ bit1(z+1), then ROR z .. z+n-1. One round = base + c cycles.
// 7 rounds at a time (the taps see only old bits that long).
template <int N, bool ZFIX> static inline i32 stirLfsr(Nes *s, int z, int base, i32 t) {
  const i32 lim = s->ev - t;
  int left = lim / ((base + 1) * 3) - 1;
  if (left <= 0)
    return t;
  u8 *r = s->ram + z;
  u64 g = 0;
  for (int i = 0; i < N; i++)
    g = g << 8 | r[i];
  constexpr int T = N * 8;
  int cyc = 0;
  if (!ZFIX)
    while (left >= 7) {
      const u64 w = ((g >> (T - 7)) ^ (g >> (T - 15))) & 0x7F;
      g = g >> 7 | w << (T - 7);
      cyc += 7 * base + __builtin_popcountll(w);
      left -= 7;
      if (left < 7)
        left = (lim - cyc * 3) / ((base + 1) * 3) - 1;
    }
  while (left-- > 0) {
    if (ZFIX && !(g >> (T - 8)))
      break;
    const u64 c = ((g >> (T - 7)) ^ (g >> (T - 15))) & 1;
    g = g >> 1 | c << (T - 1);
    cyc += base + (int)c;
  }
  for (int i = N - 1; i >= 0; i--) {
    r[i] = (u8)g;
    g >>= 8;
  }
  return t + cyc * 3;
}

// Donkey Kong 3: v += $110F, c = bit15 ^ bit7, ROR of two bytes; runs while $30 is 0
static inline i32 stirDk3(Nes *s, i32 t) {
  if (s->ram[0x30])
    return t;
  const i32 lim = s->ev - t;
  int left = lim / (66 * 3) - 1;
  if (left <= 0)
    return t;
  u8 *r = s->ram + 0x6F0;
  u32 v = r[0] | r[1] << 8, q = r[2] << 8 | r[3];
  int cyc = 0;
  while (left-- > 0) {
    v = (v + 0x110F) & 0xFFFF;
    const u32 c = ((v >> 15) ^ (v >> 7)) & 1;
    cyc += 65 + c;
    q = q >> 1 | c << 15;
  }
  r[0] = v;
  r[1] = v >> 8;
  r[2] = q >> 8;
  r[3] = q;
  return t + cyc * 3;
}

// DEY/DEX; BNE self: all rounds but the last
#define COUNTDOWN(R)                                                                                         \
  do {                                                                                                       \
    i32 k_ = (s->ev - t) / 15 - 1;                                                                           \
    const i32 n_ = (R ? (i32)R : 256) - 1;                                                                   \
    if (k_ > n_)                                                                                             \
      k_ = n_;                                                                                               \
    if (k_ > 0) {                                                                                            \
      R = (R - k_) & 0xFF;                                                                                   \
      t += k_ * 15;                                                                                          \
    }                                                                                                        \
  } while (0)
} // namespace nes
