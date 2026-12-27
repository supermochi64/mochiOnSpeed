// Fast NES core for searches: NTSC, exact timing, no picture and no sound output.
// The machine state is plain data, so a save state is one copy. See docs/CPP.md.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <utility>
#ifdef __x86_64__
#include <immintrin.h>
#endif
namespace nes {
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t i32;
typedef int64_t i64;

enum { A = 1, B = 2, SELECT = 4, START = 8, UP = 16, DOWN = 32, LEFT = 64, RIGHT = 128 };

static constexpr int FR = 341 * 262; // dots per frame

struct Nes;
struct Api;

struct Rom {
  std::vector<u8> prg, chr;
  int prg8 = 0, chr1 = 0, mapper = 0;
  bool vert = false, four = false, chrRam = false, wram = false;
  u32 crc = 0;
  std::string path;
  size_t stateSize = 0;
  const void *aot = nullptr;
  bool hasAot = false;
  u8 quicknes = 0; // timing profile: 0 = NesHawk (default), 2 = QuickNes. Set it before creating a Nes
  bool load(const char *p, bool useAot = true);
};

// Everything the machine is. The last parts exist only when the cartridge has them:
// copy rom.stateSize bytes, not sizeof(State).
struct alignas(64) State {
  // CPU
  u16 pc;
  u8 a, x, y, sp, fc, fv, fi, fd, jam, ob;
  u32 nz; // Z: (nz&0xFF)==0, N: nz&0x8080
  // time: PPU dots since this frame's vblank start; abs = that moment since power on
  i32 t, ev;
  i64 abs;
  u32 nframe;
  i32 fst; // start of the current frame relative to the time base (0 between frames)
  i32 nmiAt, irqAt, brT, fiT, npT, opStart;
  u8 fiP, opLast, nmiPend, irqLine, vblClr, skDone, skip, odd;
  // PPU
  u8 ctrl, mask, stat, oamaddr, w, fx, rdbuf, pl;
  u16 v, tt;
  // pads
  u8 strobe, pad[2];
  u8 padPos[2];
  u8 latch_[2];
  // APU (what a program can see)
  u8 dmcOn, dmcLoop, dmcBuf, dmcLenReg;
  u16 dmcLen, dmcPer;
  i32 dmcNext, dmcFetch;
  u8 en, len[4], halt[4], fcMode, fcInh, fcIrq, fcStep;
  u8 dmcAdr, dmcSA, dmcSL; // $4012, then $4012 and $4013 of the running sample
  i32 fcAt;
  // mapper
  u8 m[12];
  u8 bank[4];
  u16 chr[8];
  u8 mir;
  u8 wramOn;
  u8 irqEn, irqRe, irqCnt, irqLat;
  i32 mmcNext;
  u8 mmcLine;
  u8 ovl;
  u8 db; // last byte on the bus while code runs from open bus
  i32 m1T;
  alignas(64) u8 ram[0x800];
  u8 oam[256];
  u8 pal[32];
  u8 _p2[32];
  u8 vram[0x800];
  u8 opt[0x4000]; // cartridge RAM 8K (if any), then pattern RAM 8K (if any)
};

// Execution profile for the translator. Attach with nes.cov = &c (slow).
// Index: (bank8K * 4 + window) * 8192 + offset. The last bank is code in cartridge RAM, wcode = its bytes.
struct Cov {
  std::vector<u32> exec, jump;
  u64 instr = 0;
  FILE *tr = nullptr;
  std::vector<u8> wcode;

  Cov(const Rom &r) : exec((r.prg8 + 1) * 32768), jump((r.prg8 + 1) * 32768), wcode(8192) {}
};

#ifdef __clang__
typedef __attribute__((preserve_none)) void Fn(Nes *, u32, u32, u32, u32, u32, u32, u32, u32, i32);
typedef Fn *const *FnTab;
#else
typedef const void *FnTab;
#endif
struct alignas(64) Nes : State {
  const u8 *pg[8];
  FnTab disp[8];
  const Rom *rom;
  u8 *wram;
  u8 *chrram;
  u8 qn, stop, newFrame, stopOnPoll, useAot, relatch;
  const u16 *pollq;
  u32 polln, polli;
  u32 polls;
  Cov *cov;
  void (*onPoll)(Nes &, int);
  u32 kb[1];
  u64 spSig;
  u32 spPc;

  explicit Nes(const Rom &r) {
    memset((void *)this, 0, sizeof *this);
    rom = &r;
    useAot = r.hasAot;
    power();
  }

  Nes(const Nes &) = delete;
  void power(); // power on, work RAM pattern of BizHawk (00 00 00 00 FF FF FF FF ...)
  void reset(); // reset button (the next frame starts with it)

  // one video frame, from vblank to vblank
  void frame(int p1, int p2 = 0) {
    pad[0] = p1;
    pad[1] = p2;
    run();
  }

  // run until the game reads the pads (returns 1: set pad[] and go on) or to the end of the frame (returns 0)
  int toPoll();

  // the rest of the frame after toPoll() == 1. Save there once, then load + finish per input:
  // the part of the frame before the pads are read runs only once
  void finish(int p1, int p2 = 0) {
    pad[0] = p1;
    pad[1] = p2;
    relatch = 1;
    run();
  }

  void save(State &d) const { copy(&d, this, rom->stateSize); }

  void load(const State &d) {
    copy((State *)this, &d, rom->stateSize);
    changed();
  }

  // call this after writing into the State part from outside
  void changed() {
    if (kb[0] != *(const u32 *)bank)
      remap();
    relatch = 0;
  }

  size_t size() const { return rom->stateSize; }

  static inline void copy(void *d, const void *s, size_t n) {
#ifdef __AVX2__
    __m256i *D = (__m256i *)d;
    const __m256i *S = (const __m256i *)s;
    for (size_t i = 0; i < n / 32; i += 2) {
      _mm256_store_si256(D + i, _mm256_load_si256(S + i));
      _mm256_store_si256(D + i + 1, _mm256_load_si256(S + i + 1));
    }
#else
    memcpy(d, s, n);
#endif
  }

  u8 peek(u16 q) const {
    return q < 0x2000            ? ram[q & 0x7FF]
           : q >= 0x8000         ? pg[q >> 13][q & 0x1FFF]
           : q >= 0x6000 && wram ? wram[q & 0x1FFF]
                                 : 0;
  }

  void run();
  void remap();

  void setAot(bool on) {
    useAot = on && rom->hasAot;
    remap();
  }
};
} // namespace nes
