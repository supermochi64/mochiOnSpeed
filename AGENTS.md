# Working with mochiOnSpeed

These are instructions for AI assistants. People find the same steps in README.md and docs/GUIDE.md.

mochiOnSpeed finds fast inputs for NES games by searching. You do the thinking around it: find the memory addresses,
describe the goal, start searches, judge the results, improve. The search does the trying. Do not write inputs for a
whole level by hand, and do not try to solve the game by looking at single pictures.

Everything runs through `./mos` in this folder. With MCP the tools have the same names.
`./mos help` lists the commands, `./mos status` shows all games and what is missing. docs/GUIDE.md explains every setting.

## The loop

1. **Look.** `./mos status NAME`, `games/NAME/NOTES.md` if it exists, and `./mos picture NAME start.inp last`.
   The start must end where the player can move. If not, extend it:
   `./mos try NAME "none 60, start 1, none 200" after=none save=start.inp`, then look at `games/NAME/try.png`.
2. **Addresses.** `./mos guess NAME`. Test the candidates: `./mos try NAME "R+B 60, none 30" 86 6D 57`,
   and `./mos find` or `./mos watch` for others (lives, state of the player, level number).
   If you know addresses of a famous game from memory, test them the same way before you trust them.
3. **Describe.** Edit `games/NAME/game.cfg`. Begin with a goal that is only 100 to 200 frames away.
4. **Test the description.** `./mos values NAME RUN` with a run that moves in the right direction. The score must rise,
   `dead` must not appear, and the goal must not be true at the start.
5. **Search.** Once `./mos fast NAME`, then `./mos search NAME` with a small width (`w=5000`), then a larger one.
6. **Judge.** Read the log:
   - few `duplicates`: something in the RAM still counts. Extend `ignore` with counters, sound and score
   - the best score stops rising: the attempts are stuck. Use `bucket`, add buttons, or change the score
   - look at the best attempt: `./mos picture NAME best 200-400/25`, or `games/NAME/work/PART.lead.inp` without a result
7. **Go on.** Add the next `[part ...]`. The first frame at a place is not always the best start for the next part:
   ask for speed in the goal too, and try `more=5`.
8. **Improve.** Larger `w`, more buttons (Left, no button, Up, Down), another score. Compare the frame numbers.
9. **Check and export.** `./mos check NAME`, then `./mos export NAME best NAME.bk2`.

Write short notes into `games/NAME/NOTES.md`: addresses with proof, what was tried, the frame count of each result,
what did not work. The next session starts there.

## Rules

- **Only report what was checked.** A result counts after `./mos check NAME` says that the goal is reached. Give the frame
  number from its output. Do not call something a record: you do not know all runs. The user should play the movie in
  BizHawk before publishing it.
- **`exact` or not.** Only if the log says `exact` it is proven that nothing faster exists, and only for these buttons,
  this start and this `ignore` list. Otherwise say "the best found so far".
- **The goal must be the real thing.** If the search reaches the goal in a strange way (a wrong address, a glitch that
  ends the level broken), tell the user and correct the goal. Do not present it as a success.
- **Do not wear out the computer.** The process needs about three times `mem`. Look at the free memory first, start with
  `mem=1000`, leave two processor threads free, and run one search at a time. Ask before a search of more than an hour.
- **ROMs belong to the user.** Never download one, never send one anywhere, never commit one. `games/` and `build/` stay out
  of git: they contain the game and its translated code.
- **Leave `core/` and `tools/` alone** unless the user asks for a change there. After a change `./mos test` must pass.
- Expressions in `game.cfg` are C++ and run on this computer. Do not copy them from places the user does not trust.
- Do not publish, upload or submit anything unless the user asks for it.

## Quick reference

```
let x = word(0x86, 0x6D)      two bytes, low and high        ram[0x57]     one byte of the work RAM
let v = sbyte(0x57)           with sign                      mem(0x6000)   one byte anywhere
buttons = R+B, R+A+B, R+A, R, L, none
score   = x * 256 + v * 64    larger is kept first
goal    = x >= 1000 && v >= 40
dead    = ram[0x0E] == 0x0B
ignore  = 0x09, 0x7E0-0x7EF
bucket  = ram[0xCE] / 16      with buckets = 16
```

Buttons: `A B Select Start U D L R none`, joined with `+`. Pad 2 behind a bar: `R+A | L`. Frames count from 1.
