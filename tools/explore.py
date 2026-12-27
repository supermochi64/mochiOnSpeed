"""Finds out things about a game: inputs written as text, and which addresses are the position of the player."""
import re

import movie

BUTTONS = {"A": 1, "B": 2, "SELECT": 4, "START": 8, "UP": 16, "U": 16, "DOWN": 32, "D": 32,
           "LEFT": 64, "L": 64, "RIGHT": 128, "R": 128, "NONE": 0, "": 0}


def pads(text):
    """ "R+A" or "R+A | L" -> (pad1, pad2) """
    out = [0, 0]
    for i, pad in enumerate(text.split("|")):
        for key in pad.split("+"):
            if key.strip().upper() not in BUTTONS or i > 1:
                raise SystemExit(f"mos: unknown button: {text.strip()}")
            out[i] |= BUTTONS[key.strip().upper()]
    return tuple(out)


def inputs(text):
    """ "R+B 60, R+A+B 20, none 5" -> one line per frame """
    out = []
    for item in filter(None, (t.strip() for t in re.split(r"[,;\n]", text))):
        m = re.fullmatch(r"(.*?)(?:[\s*x]+(\d+))?", item)
        first = re.fullmatch(r"(\d+)[\s*x]+(.+)", item)
        keys, count = (first[2], first[1]) if first else (m[1], m[2] or 1)
        out += [(*pads(keys), "")] * int(count)
    if not out:
        raise SystemExit('mos: no inputs. Write them like this: "R+B 60, R+A+B 20, none 5"')
    return out


def frame_list(text, last):
    """ "300" or "100,200,300" or "100-400/50" or "last" -> frame numbers """
    out = []
    for item in text.replace("last", str(last)).split(","):
        m = re.fullmatch(r"\s*(\d+)(?:-(\d+)(?:/(\d+))?)?\s*", item)
        if not m:
            raise SystemExit(f"mos: frames are written like 300 or 100,200 or 100-400/50, not {item}")
        a, b = int(m[1]), int(m[2] or m[1])
        out += range(a, b + 1, int(m[3] or max(1, (b - a) // 11)) or 1)
    if not out or min(out) < 1 or len(out) > 60:
        raise SystemExit("mos: 1 to 60 frames, and the first frame is 1")
    return sorted(set(out))


def montage(pictures, columns):
    """RGB pictures of 256 x 240 -> one big picture (rgb, width, height)"""
    empty = bytes(256 * 240 * 3)
    rows = [pictures[i:i + columns] for i in range(0, len(pictures), columns)]
    out = bytearray()
    for row in rows:
        row = row + [empty] * (columns - len(row))
        for y in range(240):
            out += b"".join(p[y * 768:y * 768 + 768] for p in row)
    return bytes(out), 256 * columns, 240 * len(rows)


# ---------------------------------------------------------------- which address is what?
LENGTH = 120
TRIALS = {"idle": [0] * LENGTH, "right": [128] * LENGTH, "left": [64] * LENGTH, "jump": [1] * LENGTH,
          "run": [130] * LENGTH,
          "release": [128] * (LENGTH // 3) + [0] * (LENGTH - LENGTH // 3)}


def _steps(values):
    return [(b - a + 128) % 256 - 128 for a, b in zip(values, values[1:])]


def _high_bytes(series, low):
    """bytes that go up by one exactly when the low byte passes 255 (with Right, or Right + B)"""
    for trial in ("right", "run"):
        x = series(trial, low)
        wraps = {i for i in range(LENGTH) if x[i] - x[i + 1] > 128}
        if wraps:
            break
    else:
        return []
    out = []
    for b in range(0x800):
        steps = _steps(series(trial, b))
        if b != low and {i for i, d in enumerate(steps) if d} == wraps and all(d in (0, 1) for d in steps) \
                and not any(_steps(series("idle", b))):
            out.append(b)
    return out


def guess(start, dump):
    """start: inputs up to a moment where the player can move. dump(inputs) -> work RAM of the last LENGTH + 1
    frames. The same moment is played several times with different buttons."""
    ram = {}
    for name, buttons in TRIALS.items():
        ram[name] = dump(start + [(pad, 0, "") for pad in buttons])

    def series(name, a):
        return [frame[a] for frame in ram[name]]

    result = {"position": [], "speed": [], "height": [], "counters": []}
    for a in range(0x800):
        if 0x100 <= a < 0x300 and a >= 0x200:
            continue  # nearly always the copy of the sprites
        idle, right = series("idle", a), series("right", a)
        still = _steps(idle)
        if any(still):
            changes = sum(1 for d in still if d)
            if changes >= LENGTH * 0.9 and len(set(still)) <= 2 and idle == right:
                result["counters"].append(a)
            continue
        s = _steps(right)
        up, down = sum(d > 0 for d in s), sum(d < 0 for d in s)
        release = series("release", a)
        gone = sum(_steps(release))  # a position stays where it is after Right is released, a speed goes back
        if up >= 8 and not down and sum(s) >= 16 and gone >= 8 and max(s) <= 16:
            result["position"].append((a, _high_bytes(series, a), sum(s)))
        elif up >= 5 and gone == 0 and right[0] == 0 and 0 < max(right) < 128:
            result["speed"].append((a, max(right)))
        j = _steps(series("jump", a))
        moving = [d for d in j if d]
        if len(moving) >= 12 and moving[0] < 0 < moving[-1] and sum(j) == 0 and max(map(abs, j)) < 16:
            turns = sum(1 for x, y in zip(moving, moving[1:]) if (x < 0) != (y < 0))
            if turns == 1:
                result["height"].append((a, -min(sum(j[:i]) for i in range(len(j)))))
    result["position"].sort(key=lambda p: (-p[2], p[0]))  # the player moves at least as far as the camera
    return result


def report(r, name):
    """the result as text, with lines that can be copied into game.cfg"""
    def adr(a):
        return f"0x{a:02X}"

    if not r["position"]:
        return ("Nothing moves to the right when Right is held. Probably the run does not end at a moment where the\n"
                "player can move (title screen, level intro), or this game moves in another way.\n"
                f'Look at it:  ./mos picture {name} start.inp last\n'
                f'Go further:  ./mos try {name} "none 60, start 1, none 120" after=start.inp save=start.inp')
    out = []
    out.append("Position (rises while Right is held, still without buttons):")
    for a, high, way in r["position"][:12]:
        pair = f"   with {', '.join(adr(h) for h in high[:4])} as high byte" if high else ""
        out.append(f"  {adr(a)}  {way:+d} in {LENGTH} frames{pair}")
    out.append("Speed (rises while Right is held, goes back afterwards):")
    out += [f"  {adr(a)}  up to {v}" for a, v in r["speed"][:12]] or ["  none found"]
    out.append("Height (goes away and comes back after A):")
    out += [f"  {adr(a)}  {h} high" for a, h in r["height"][:12]] or ["  none found"]
    out.append("Counters (run by themselves, good for ignore):")
    out.append("  " + (", ".join(adr(a) for a in r["counters"][:24]) or "none found"))
    a, high, _ = r["position"][0]
    out.append("\nA first idea for game.cfg, please test it:")
    out.append("  let x     = " + (f"word({adr(a)}, {adr(high[0])})" if high else f"ram[{adr(a)}]"))
    if r["speed"]:
        out.append(f"  let speed = sbyte({adr(r['speed'][0][0])})")
    out.append("  score     = x" + (" * 16 + speed" if r["speed"] else ""))
    if r["counters"]:
        out.append("  ignore    = " + ", ".join(adr(c) for c in r["counters"][:24]))
    out.append(f"Then see how the values change:  ./mos values {name} RUN")
    return "\n".join(out)
