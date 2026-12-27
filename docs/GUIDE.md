# Guide

## How the search works

The search goes frame by frame. From every state it keeps, it tries every button combination you allow. Then:

1. Attempts that are `dead` are removed.
2. Attempts that lead to the same state are merged. Bytes in `ignore` do not count for that.
3. If more than `w` attempts are left, those with the best `score` stay.

This repeats until one attempt reaches the `goal`. Because all attempts are at the same frame, the first one that
arrives is the fastest **of those that were kept**.

As long as nothing had to be removed in step 3, the log says `exact`. If the goal is found in an exact search, no
faster way exists with these buttons, this start and this `ignore` list. Otherwise the result is only the best
that was found, and a larger `w`, another score or more buttons can still beat it.

## Settings in game.cfg

| Setting | Meaning |
|---|---|
| `rom` | the ROM file |
| `start` | movie or .inp with the inputs before the search |
| `start_frames` | use only that many frames of it |
| `buttons` | allowed inputs: `A B Select Start U D L R none`, joined with `+`. `R+A \| L` is pad 1 and pad 2. `all` = 36 combinations |
| `hold` | frames per decision |
| `let NAME = ...` | a name for an expression, usable in all lines below |
| `score` | larger is better |
| `goal` | true when finished |
| `dead` | true when the attempt is lost |
| `ignore` | RAM ranges that do not matter for "same state" |
| `bucket`, `buckets` | sorts attempts into groups (0 to `buckets` - 1), each group keeps its share of the width |
| `bound` | at least this many more steps are needed from here |
| `options` | default options for this game or part |
| `author`, `title` | written into exported movies |

Options, in `game.cfg` or behind the command:

| Option | Meaning | Default |
|---|---|---|
| `t=` | threads | all but two |
| `w=` | how many attempts are kept per step | 100000 |
| `d=` | give up after this many steps | 2000 |
| `mem=` | memory for the states, in MB. The width shrinks when it is full | 2000 |
| `more=` | go on this many steps after the first result | 0 |
| `log=` | print every n steps | 10 |
| `resume` | go on after an interruption (saved every 20 steps) | |

The process can need about three times `mem`. Start small and watch it.

## Getting good results

**Start with a short part.** One screen or one obstacle, 100 to 300 frames. Then the next part.

**The `ignore` list matters most.** A frame counter makes every state look new, so nothing is merged. Good
candidates: frame counters, the timer, the score, sound variables, the copy of the sprites (often 0x200-0x2FF).
Never ignore the random number or an enemy timer if it can change what happens later.
If the log shows only a few `duplicates`, the list is too short.

**Put speed into the score.** An attempt that is one pixel behind but faster is usually better:
`score = x * 256 + speed * 64`.

**Use buckets when progress is not only "to the right".** With `bucket = ram[0xCE] / 16`, attempts high up on a
ladder survive next to those that run into the wall below.

**Think about the goal.** The first frame at a place is not always the best start for the next part. Ask for the
speed too: `goal = x >= 1100 && speed >= 40`.

**Allow strange buttons.** Many tricks need left, or no button for a single frame.

**Prove it.** With a small `buttons` list, a good `ignore` list and a `bound`, short parts can finish as `exact`.

## Finding addresses

`mos guess NAME [RUN]` does the first step alone. It plays from the end of the run with no button, Right, Right + B,
Left and A, and lists the bytes that behave like a position, a speed, a height or a counter. The run must end at a
moment where the player can move. It is a guess: test it with `mos values`.

`mos values NAME RUN` prints every `let` value, the score and the goal of `game.cfg` along a run. Do this before
every long search, it finds most mistakes in seconds.

`mos find NAME RUN FROM TO HOW [MIN]` compares every byte between two frames of a run:

- `up`: rises at least MIN times and never falls. The position while running to the right
- `down`: the same for falling, for example a timer
- `same`: never changes. The number of lives, the level
- `change`: changes at least MIN times

Positions often have two or three bytes: pixels, screen number, and a part behind the point. The part behind the
point changes in almost every frame while you walk slowly. Use it in the score.

For many games the addresses are known already, for example at
[TASVideos](https://tasvideos.org/GameResources/NES) and [Data Crystal](https://datacrystal.tcrf.net).

## Frames

`mos` counts frames from 1, from power-on: line 1 of an .inp file is frame 1. After "frame 100" means after the
100th line.

An .inp file has one line per frame: pad 1 and pad 2 in hex. A=01, B=02, Select=04, Start=08, Up=10, Down=20,
Left=40, Right=80. So `82 00` is Right + B. You can edit it by hand.

## Inputs as text

`mos try NAME "R+B 60, R+A+B 20, none 5"` plays Right + B for 60 frames, then Right + A + B for 20, then nothing for 5.
It starts after `start.inp`. Use `after=RUN` for another start, `after=none` for power-on, and `save=NAME.inp` to keep
the whole run in the folder of the game. The picture is `games/NAME/try.png`.

`mos picture NAME RUN 100-400/50` puts frames 100, 150, 200 ... 400 into one picture.

## Is it real?

1. `mos check NAME` replays the run with the normal and the fast version and tests the goal.
2. `mos export NAME best run.bk2`, then play it in BizHawk (NES core: NesHawk).
3. For a full comparison run `tools/dump_ram.lua` in BizHawk and use `mos compare NAME best ram.dump`.

"Cut in the middle of an instruction" is not an error: BizHawk ends a frame at an exact moment, mochiOnSpeed
finishes the instruction first. "Wrong" is an error. In that case trust BizHawk.

Pictures and videos from `mos` are only a preview. Status bars and other effects in the middle of the picture are
drawn at the wrong place.

## Problems

| | |
|---|---|
| `mapper N not supported` | this kind of cartridge does not work yet |
| the goal is never reached | is `score` right? Try `mos picture NAME games/NAME/work/PART.lead.inp FRAME` |
| the best score stops rising | the attempts are stuck: use a bucket, or add buttons |
| the computer gets slow | use a smaller `t=` and `mem=` |
| C++ errors in a `.cpp` below `games/` | a typing error in one of the expressions in game.cfg |
