// CPU building blocks shared by the interpreter and translated games (clang only: preserve_none + musttail)
#pragma once
#include "nes.h"
#define PN          __attribute__((preserve_none))
#define TAIL        __attribute__((musttail)) return
#define LIKELY(x)   __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define ARGS        Nes *s, u32 pc, u32 a, u32 x, u32 y, u32 sp, u32 nz, u32 fc, u32 fv, i32 t
#define PASS(PC)    s, PC, a, x, y, sp, nz, fc, fv, t

namespace nes {
typedef u32 RdF(Nes *, u32, i32) __attribute__((preserve_most));
typedef i32 WrF(Nes *, u32, u32, i32) __attribute__((preserve_most));
typedef i32 SpF(Nes *, u32, u64, i32) __attribute__((preserve_most));

struct Api {
  Fn *interp;
  RdF *rd;
  WrF *wr;
  SpF *spin;
};

struct AotTab {
  u32 crc, ver, n;
  const u32 *key;
  Fn *const *fn;
  Api *api;
}; // key = bank8K<<16 | address

static constexpr u32 AOTVER = sizeof(Nes) * 100 + 1;
extern "C" {
PN void nes_interp(ARGS); // run instructions until the next jump, then try translated code again
u32 nes_rd(Nes *s, u32 ea, i32 t) __attribute__((preserve_most)); // reads of $2000-$7FFF
i32 nes_wr(Nes *s, u32 ea, u32 v, i32 t)
    __attribute__((preserve_most)); // writes to $2000-$FFFF, returns the new time
i32 nes_spin(Nes *s, u32 pc, u64 sig, i32 t)
    __attribute__((preserve_most)); // wait loop without writes: jump to just before the next event
}
#define DISP(PC) s->disp[(PC) >> 13][(PC) & 0x1FFF]
#define GO(PC)                                                                                               \
  do {                                                                                                       \
    u32 q_ = (PC);                                                                                           \
    TAIL DISP(q_)(PASS(q_));                                                                                 \
  } while (0)
#define RD(E)                                                                                                \
  ({                                                                                                         \
    u32 e_ = (E);                                                                                            \
    LIKELY(e_ < 0x2000) ? (u32)s->ram[e_ & 0x7FF]                                                            \
    : e_ >= 0x6000      ? (u32)s->pg[e_ >> 13][e_ & 0x1FFF]                                                  \
                        : nes_rd(s, e_, t);                                                                  \
  })
// indexed read: when the page is crossed, the bus still holds the high byte from before the indexing (open
// bus)
#define RDX(E, B)                                                                                            \
  ({                                                                                                         \
    u32 e_ = (E), b_ = (B);                                                                                  \
    LIKELY(e_ < 0x2000) ? (u32)s->ram[e_ & 0x7FF]                                                            \
    : (e_ >= 0x8000 || (e_ >= 0x6000 && !((e_ ^ b_) & 0xFF00)))                                              \
        ? (u32)s->pg[e_ >> 13][e_ & 0x1FFF]                                                                  \
        : nes_rd(s, e_ | (b_ & 0xFF00) << 8 | 1u << 24, t);                                                  \
  })
#define SZ(E, V) s->ram[E] = (V)
#define WR(E, V)                                                                                             \
  do {                                                                                                       \
    u32 e_ = (E);                                                                                            \
    if (LIKELY(e_ < 0x2000))                                                                                 \
      s->ram[e_ & 0x7FF] = (V);                                                                              \
    else                                                                                                     \
      t = nes_wr(s, e_, (V), t);                                                                             \
  } while (0)
#define SPIN(N)                                                                                              \
  do {                                                                                                       \
    const u64 g_ =                                                                                           \
        a | x << 8 | y << 16 | (u64)sp << 24 | (u64)nz << 32 | (u64)fc << 48 | (u64)fv << 49 | (u64)1 << 63; \
    if (g_ == s->spSig && (N) == s->spPc)                                                                    \
      t = nes_spin(s, N, g_, t);                                                                             \
    else {                                                                                                   \
      s->spSig = g_;                                                                                         \
      s->spPc = (N);                                                                                         \
    }                                                                                                        \
  } while (0)
#define ZP(E) ((u32)s->ram[E])
#define PUSH(V)                                                                                              \
  do {                                                                                                       \
    s->ram[0x100 | sp] = (V);                                                                                \
    sp = (sp - 1) & 0xFF;                                                                                    \
  } while (0)
#define POP()                                                                                                \
  ({                                                                                                         \
    sp = (sp + 1) & 0xFF;                                                                                    \
    (u32) s->ram[0x100 | sp];                                                                                \
  })
#define NZ(V) nz = (V)
#define FN    (nz & 0x8080)
#define FZ    (!(nz & 0xFF))
#define ADC(M)                                                                                               \
  do {                                                                                                       \
    u32 m_ = (M), r_ = a + m_ + fc;                                                                          \
    fv = ((~(a ^ m_) & (a ^ r_)) >> 7) & 1;                                                                  \
    fc = r_ >> 8;                                                                                            \
    a = r_ & 0xFF;                                                                                           \
    nz = a;                                                                                                  \
  } while (0)
#define CMP(R, M)                                                                                            \
  do {                                                                                                       \
    u32 m_ = (M);                                                                                            \
    fc = (R) >= m_;                                                                                          \
    nz = ((R) - m_) & 0xFF;                                                                                  \
  } while (0)
#define BIT_(M)                                                                                              \
  do {                                                                                                       \
    u32 m_ = (M);                                                                                            \
    fv = (m_ >> 6) & 1;                                                                                      \
    nz = (a & m_) | ((m_ & 0x80) << 8);                                                                      \
  } while (0)
#define GETP(B)                                                                                              \
  ((FN ? 0x80u : 0u) | (fv << 6) | 0x20u | (B) | (u32)s->fd << 3 | (u32)s->fi << 2 | (FZ ? 2u : 0u) | fc)
#define SETP(P)                                                                                              \
  do {                                                                                                       \
    u32 p_ = (P);                                                                                            \
    fv = (p_ >> 6) & 1;                                                                                      \
    s->fd = (p_ >> 3) & 1;                                                                                   \
    s->fi = (p_ >> 2) & 1;                                                                                   \
    nz = ((p_ & 2) ? 0 : 1) | ((p_ & 0x80) ? 0x8000 : 0);                                                    \
    fc = p_ & 1;                                                                                             \
    if (s->irqLine)                                                                                          \
      s->ev = INT32_MIN;                                                                                     \
  } while (0)
#define PX(BASE, EA) (3 * (i32)((((BASE) ^ (EA)) >> 8) & 1))
} // namespace nes

#include "stir.h"
