# Using C++

`game.cfg` is turned into a small C++ program in `games/NAME/work/PART.cpp`. If you need more, copy that file to
`games/NAME/PART.cpp` and change it: `mos search` then uses yours.

```cpp
#include "core/search.h"
using namespace nes;

struct Game {
  std::vector<u16> prefix;   // inputs from power-on to the start of the search (pad 1 | pad 2 << 8)
  int step = 1;              // frames per decision
  Mask mask;                 // which RAM bytes count for "same state"

  int inputs(const Nes &n, int depth, u16 *list) {   // may depend on the state
    list[0] = RIGHT | B;
    list[1] = RIGHT | A | B;
    return n.ram[0x1D] == 0 ? 2 : 1;
  }
  i64 score(const Nes &n, int depth) { return n.ram[0x86]; }   // or DEAD
  bool goal(const Nes &n, int depth) { return n.ram[0x86] > 200; }
  H128 key(const Nes &n) { return hash(n, mask); }
};
```

Optional: `int bucket(const Nes &)` with `int buckets()`, and `int bound(const Nes &)`.

## The emulator alone

```cpp
static Rom rom;
rom.load("game.nes");
Nes n(rom);                      // power-on. One Nes per thread, it cannot be copied
n.frame(RIGHT | B, 0);           // one frame
n.ram[0x86]; n.oam[0]; n.vram[0]; n.peek(0x8000);

alignas(64) static State s;
n.save(s);                       // about 0.15 microseconds
n.load(s);
```

The part of a frame before the pads are read is the same for all inputs. Run it once:

```cpp
if (n.toPoll()) {                // stops where the game reads the pads
  n.save(s);
  for (int pads : list) {
    n.load(s);
    n.finish(pads);              // the rest of the frame
  }
}
```

More than one input per frame (like BizHawk's SubNESHawk):

```cpp
std::vector<u16> list = {0x0001, 0x0080};   // one entry per reading of the pads
n.pollq = list.data(); n.polln = list.size(); n.polli = 0;
n.frame(0, 0);
```

Timing profile: `rom.quicknes = 2` before creating `Nes` gives the timing of the QuickNes core.
It is less tested than NesHawk timing.

Build your own program with:

```
clang++ -std=c++20 -O2 -march=native -I. my.cpp build/libnes.a -ldl -lpthread -rdynamic
```

It uses the fast version of a game when the variable `MOS_FAST` points to `build/fast`.
