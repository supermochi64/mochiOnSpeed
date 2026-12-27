<p align="center">
  <img src="docs/logo.png" alt="mochiOnSpeed logo" width="400">
</p>

# mochiOnSpeed

Find fast NES speedruns by searching: a very fast, exact NES emulator with a parallel search on top.
Use it by hand, or let your AI assistant do the work.

## About

A tool-assisted speedrun (TAS) is a list of button presses, one for every frame, that finishes a game as fast as
possible. Making one by hand takes weeks of trying. mochiOnSpeed does the trying: you say what the goal is, it plays
the game millions of times, keeps the best attempts and writes the winner as a movie for BizHawk or FCEUX.

You describe a game in a small text file: which buttons may be pressed, what counts as progress, and when the
goal is reached. That file is all it needs. You can write it yourself, `mos guess` helps with the addresses, or an
AI assistant writes it, starts the searches, looks at the pictures and improves the settings until it is fast.

It is made by mochi64 for everybody who likes speedruns: beginners who want to see a first run in a minute,
TAS makers who want to save frames in a hard room, and people who want to see what their AI can do in a real game.

- **Fast:** about 10,000 to 50,000 frames per second and thread, usually 100,000 to 300,000 after `mos fast`
- **Exact:** compared with BizHawk's NesHawk core, the memory of every frame, on 24 movies of real games
- **Easy:** no programming needed to start, a small demo game is included, and `./mos` always tells you the next step
- **Made for AI too:** one command starts your assistant on a game, and an MCP server connects AI apps

![The demo game](docs/demo.png)

## Start

You need Linux on a 64 bit Intel or AMD processor with AVX2 (on Windows: WSL), Python 3.10 or newer, `make`, and
clang 19 or newer (tested with 22 and 23).

```
sudo pacman -S clang make            # Arch
sudo dnf install clang make          # Fedora
sudo apt install clang-19 make       # Debian, Ubuntu (or a newer number)
```

```
git clone https://github.com/supermochi64/mochiOnSpeed
cd mochiOnSpeed
./mos setup
./mos demo
```

The demo takes 10 to 20 seconds. It searches the fastest way through the included game, replays it from
power-on, and puts two movies and a picture into `games/demo`.

## With an AI assistant

```
./mos new mygame "My Game.nes" start.fm2
./mos ai mygame "reach the flag of the first level as fast as possible"
```

`mos ai` starts Claude Code, Codex or Gemini CLI, whichever you have, with your own account. The assistant reads
[AGENTS.md](AGENTS.md), finds the addresses, writes the goal, runs the searches, looks at the pictures and checks the
result. You can watch and talk to it the whole time. Any other assistant works too:
`./mos ai mygame "..." --print` prints the text to paste.

For AI apps without a terminal there is an MCP server, `./mos mcp`. [docs/AI.md](docs/AI.md) shows how to connect it.

The search itself needs no AI and no internet.

## By hand

You need your own ROM file, and best a movie that already plays to the point where the search should begin.

```
./mos new                                    # asks for everything
./mos new mygame "My Game.nes" start.fm2     # the same in one line: .fm2, .bk2, .fcm or .inp
```

No movie? Write the way through the title screen as text, and look at the picture:

```
./mos try mygame "none 60, start 1, none 200" after=none save=start.inp
```

**1. Find the addresses.** `guess` presses buttons and looks which bytes behave like a position, a speed or a height:

```
./mos guess mygame
./mos watch mygame start.inp 86 6D 57        # print addresses whenever they change
```

**2. Describe the goal** in `games/mygame/game.cfg`:

```
let x   = word(0x86, 0x6D)
buttons = R+B, R+A+B, R+A, R, none
score   = x
goal    = x >= 1000
dead    = ram[0x0E] == 0x0B
ignore  = 0x00-0x08, 0x7E0-0x7EF
```

**3. Search.** First see if the values make sense, then start.

```
./mos values mygame start.inp
./mos fast mygame          # once: translate the game, the emulator gets 3 to 20 times faster
./mos search mygame
```

**4. Check and export.**

```
./mos check mygame                     # replay, test the goal
./mos video mygame best                # quick preview
./mos export mygame best run.bk2       # or run.fm2
```

Always play the result in BizHawk before you call it a run.
[docs/GUIDE.md](docs/GUIDE.md) explains every setting and how to get better results.
`examples/super-mario-bros` is a complete example for a real game. `./mos new` recognises that ROM and uses it.

## What it can do

| | |
|---|---|
| Cartridges | mappers 0, 1, 2, 3, 4 and 7 (NROM, MMC1, UxROM, CNROM, MMC3, AxROM), NTSC |
| Controllers | two standard pads, one input per frame (more per frame in C++) |
| Movies | reads .bk2, .fm2, .fcm; writes .bk2 (BizHawk, NesHawk) and .fm2 (FCEUX) |
| Not possible | sound, exact pictures, PAL, Famicom Disk System, other mappers, reset during a search |

FCEUX has slightly different timing. A run made here plays in BizHawk's NesHawk core; in FCEUX some games
lose sync.

## Our runs

Published NES runs by mochi64. All are tool-assisted "game end glitch" runs: they break the game on purpose and
make it jump to its ending. Time is counted from power-on to the last input, at 60.0988 frames per second.

| Game | Version | Our run | Compared with | Status (27 December 2026) |
|---|---|---|---|---|
| Super Mario Bros. 3 | Japan, Rev 1 | **12 frames** (0.200 s) | 13 frames, [100th_Coin](https://tasvideos.org/4567M) | fastest known by last input ¹ |
| Super Mario Bros. 2 | USA | **23 frames** (0.383 s) | 698 frames, [TASVideos 7280M](https://tasvideos.org/7280M) | beaten on 27 December: 20 frames by [Daniel X Moore](https://www.youtube.com/watch?v=JV2zGRzlDwI) |
| Zelda II | USA | **917 frames** (15.26 s) | 19,946 frames, [TASVideos 4234M](https://tasvideos.org/4234M) ² | fastest known |
| Mega Man (Rockman) | Japan | **1,419 frames** (23.61 s) | 1,930 frames, [TASVideos 2601M](https://tasvideos.org/2601M) | fastest known |

- ¹ The ending itself starts on frame 16; in the 13-frame run it starts on frame 13.
- ² A different kind of run: the warp glitch, not a game end glitch. We know of no other game end glitch for Zelda II.

"Fastest known" means that we found nothing faster. These are not official TASVideos records. All four runs play to
the end in BizHawk 2.6.3 and 2.11.1; none was tested on a real console. They were found with separate search programs
written for each game, which are not part of this repository. All but Mega Man use several inputs per frame.

The runs build on the work of others: 100th_Coin (the method of changing the input many times per frame, SMB3 and
Zelda II), dillthepill08 (the glitch in Super Mario Bros. 2), pirohiko and finalfighter (Mega Man), and Arc, Inzult and
EZGames69 (the first 191 frames of Zelda II).

## Files

```
mos            the command
core/          emulator (nes.h, core.cpp) and search (search.h)
tools/         translator, movie files, assembler for the demo
examples/      the demo game and settings for a real one
docs/          guide, AI, C++ interface
AGENTS.md      how an AI assistant should work with mos
games/         your projects (not part of git)
```

## Rules of the game

- ROMs are not included. Please do not share ROMs, and do not share `build/fast`: it contains game code.
- If you publish a run, say that it was found with a search program, and with AI if you used one. Follow the rules
  of the site: some do not accept such runs.

MIT license, see [LICENSE](LICENSE) and [CREDITS.md](CREDITS.md).
