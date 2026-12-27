#!/usr/bin/env python3
"""A tiny 6502 assembler for the demo game: asm.py GAME.asm OUT.nes

name = value, label:, .org, .byte, .word, .tiles FILE (graphics), .map FILE (level).
Expressions: numbers ($hex, %binary, decimal), names, + and -, <low byte, >high byte.
Makes a 32 KB program with 8 KB graphics (mapper 0).
"""
import os
import re
import sys

from ops import O

MODES = {}
for code, info in O.items():
    MODES.setdefault((info["n"], info["md"]), code)
MODES[("SBC", "imm")] = 0xE9
MODES[("NOP", "imp")] = 0xEA
BRANCHES = {"BPL", "BMI", "BVC", "BVS", "BCC", "BCS", "BNE", "BEQ"}


class Assembler:
    def __init__(self, folder):
        self.folder = folder
        self.names = {}
        self.tiles = {}
        self.chr = bytearray(0x2000)

    def value(self, text, final):
        text = text.strip()
        if text[0] in "<>":
            v = self.value(text[1:], final)
            return v & 255 if text[0] == "<" else v >> 8
        total, sign = 0, 1
        for part in re.findall(r"[+-]|[^+\-\s]+", text):
            if part in "+-":
                sign = 1 if part == "+" else -1
                continue
            if part[0] == "$":
                v = int(part[1:], 16)
            elif part[0] == "%":
                v = int(part[1:], 2)
            elif part.isdigit():
                v = int(part)
            elif part in self.names:
                v = self.names[part]
            elif final:
                raise SystemExit(f"unknown name: {part}")
            else:
                v = 0x8000
            total, sign = total + sign * v, 1
        return total

    def load_tiles(self, file):
        """blocks of "tile X" + 8 rows of 8 characters; . 1 2 3 are the colours. X is used in the level map"""
        rows = [r.rstrip("\n") for r in open(os.path.join(self.folder, file)) if r.strip() and r[0] != "#"]
        for number, i in enumerate(range(0, len(rows), 9)):
            self.tiles[rows[i].split()[1]] = number
            for y, row in enumerate(rows[i + 1:i + 9]):
                for x, ch in enumerate(row):
                    colour = 0 if ch == "." else int(ch)
                    self.chr[number * 16 + y] |= (colour & 1) << (7 - x)
                    self.chr[number * 16 + 8 + y] |= (colour >> 1) << (7 - x)

    def operand(self, op, text, final):
        """-> (mode, value)"""
        if not text:
            return "imp", 0
        if text.upper() == "A":
            return "imp", 0
        if text[0] == "#":
            return "imm", self.value(text[1:], final)
        if op in BRANCHES:
            return "rel", self.value(text, final)
        m = re.fullmatch(r"\((.+)\),\s*[yY]", text)
        if m:
            return "izy", self.value(m[1], final)
        m = re.fullmatch(r"\((.+),\s*[xX]\)", text)
        if m:
            return "izx", self.value(m[1], final)
        m = re.fullmatch(r"\((.+)\)", text)
        if m:
            return "ind", self.value(m[1], final)
        m = re.fullmatch(r"(.+),\s*([xXyY])", text)
        index = m[2].lower() if m else ""
        v = self.value(m[1] if m else text, final)
        short = ("zp" + index) if index else "zp"
        if v < 256 and (op, short) in MODES:
            return short, v
        return ("ab" + index) if index else "abs", v

    def run(self, lines, final):
        out, pc = {}, 0x8000
        for line in lines:
            line = line.split(";")[0].strip()
            m = re.match(r"(\w+):\s*(.*)", line)
            if m:
                self.names[m[1]] = pc
                line = m[2]
            if not line:
                continue
            m = re.fullmatch(r"(\w+)\s*=\s*(.+)", line)
            if m:
                self.names[m[1]] = self.value(m[2], final)
                continue
            word, _, rest = line.partition(" ")
            rest = rest.strip()
            if word == ".org":
                pc = self.value(rest, final)
                continue
            if word == ".tiles":
                self.load_tiles(rest)
                continue
            if word == ".map":
                rows = [r.rstrip("\n") for r in open(os.path.join(self.folder, rest)) if r.strip()]
                data = [self.tiles[ch] for row in rows for ch in row]
                assert len(data) == 960, f"{rest}: need 30 rows of 32 tiles, got {len(data)} tiles"
            elif word == ".byte":
                data = [self.value(v, final) & 255 for v in rest.split(",")]
            elif word == ".word":
                data = [b for v in rest.split(",") for b in (self.value(v, final) & 255, self.value(v, final) >> 8 & 255)]
            else:
                op = word.upper()
                mode, v = self.operand(op, rest, final)
                if (op, mode) not in MODES:
                    raise SystemExit(f"cannot assemble: {line}")
                data = [MODES[op, mode]]
                size = O[data[0]]["l"]
                if mode == "rel":
                    v -= pc + 2
                    if final and not -128 <= v <= 127:
                        raise SystemExit(f"branch too far: {line}")
                if size > 1:
                    data.append(v & 255)
                if size > 2:
                    data.append(v >> 8 & 255)
            for b in data:
                out[pc] = b
                pc += 1
        return out


def assemble(source, target):
    a = Assembler(os.path.dirname(os.path.abspath(source)))
    lines = open(source).read().splitlines()
    for final in (False, False, True):
        a.chr = bytearray(0x2000)
        out = a.run(lines, final)
    prg = bytearray(0x8000)
    for at, b in out.items():
        prg[at - 0x8000] = b
    header = b"NES\x1a" + bytes([2, 1, 1, 0]) + bytes(8)
    with open(target, "wb") as f:
        f.write(header + prg + a.chr)


if __name__ == "__main__":
    assemble(sys.argv[1], sys.argv[2])
