"""Reads and writes movies: .bk2 (BizHawk), .fm2 and .fcm (FCEUX), .inp (mochiOnSpeed).

.inp is plain text, one line per frame: "p1 p2 [R]" in hex.
Bits: A=01 B=02 Select=04 Start=08 Up=10 Down=20 Left=40 Right=80. R = reset button.
Lines that start with # are comments.
"""
import base64
import hashlib
import json
import os
import struct
import zipfile

A, B, SELECT, START, UP, DOWN, LEFT, RIGHT = 1, 2, 4, 8, 16, 32, 64, 128
BK2_ORDER = (UP, DOWN, LEFT, RIGHT, START, SELECT, B, A)
BK2_CHARS = "UDLRSsBA"
FM2_CHARS = "RLDUTSBA"
BK2_BOARDS = {0: "NROM", 1: "SxROM", 2: "UxROM", 3: "CNROM", 4: "TxROM", 7: "AxROM"}


# ---- reading: every reader returns a list of (pad1, pad2, "" | "R" | "P")
def _fm2_pad(text):
    return sum(0x80 >> i for i, ch in enumerate(text[:8]) if ch not in " .")


def _fm2_flag(command):
    return "P" if command & 2 else "R" if command & 1 else ""


def _read_fm2(data):
    out = []
    if b"\nbinary 1" in data[:4000]:
        start = data.index(b"\n|") + 2
        head = data[:start].decode("latin1")
        two = "\nport1 1" in head
        size = 3 if two else 2
        for i in range(start, len(data) - size + 1, size):
            out.append((data[i + 1], data[i + 2] if two else 0, _fm2_flag(data[i])))
        return out
    for line in data.decode("latin1").splitlines():
        if line.startswith("|"):
            f = line.split("|")
            second = _fm2_pad(f[3]) if len(f) > 3 and len(f[3]) == 8 else 0
            out.append((_fm2_pad(f[2]), second, _fm2_flag(int(f[1] or 0))))
    return out


def _read_fcm(data):
    frames, _, size, _, at = struct.unpack("<5I", data[12:32])
    out, pads, flag, end = [], [0] * 4, "", at + size
    while at < end and len(out) <= frames:
        b = data[at]
        at += 1
        wait = 0
        for k in range((b >> 5) & 3):
            wait |= data[at] << (8 * k)
            at += 1
        for _ in range(wait):
            out.append((pads[0], pads[1], flag))
            flag = ""
        if b & 0x80:
            flag = {1: "R", 2: "P"}.get(b & 0x1F, flag)
        else:
            pads[(b >> 3) & 3] ^= 1 << (b & 7)
    return out[:frames]


def _read_bk2_log(text):
    out, key = [], None
    for line in text.splitlines():
        if line.startswith("LogKey:"):
            key = [g.rstrip("|").split("|") for g in line[7:].split("#")[1:]]
        elif line.startswith("|"):
            pads, flag = [0, 0], ""
            for names, field in zip(key, line.strip()[1:].split("|")):
                if names[0][:2] in ("P1", "P2"):
                    if len(names) == 8 and len(field) == 8:
                        pads[int(names[0][1]) - 1] = sum(b for ch, b in zip(field, BK2_ORDER) if ch not in " .")
                else:
                    field = field.split(",")[-1]
                    flag = "P" if "P" in field else "R" if "r" in field else flag
            out.append((pads[0], pads[1], flag))
    return out


def _read_inp(text):
    out = []
    for line in text.splitlines():
        f = line.split("#")[0].split()
        if f:
            out.append((int(f[0], 16), int(f[1], 16) if len(f) > 1 else 0, f[2] if len(f) > 2 else ""))
    return out


def read(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:3] == b"FCM":
        return _read_fcm(data)
    if data[:2] == b"PK":
        with zipfile.ZipFile(path) as z:
            names = {n.lower(): n for n in z.namelist()}
            head = z.read(names["header.txt"]).decode()
            if "SubNesHawk" in head or "SubNESHawk" in head:
                raise SystemExit(f"{path}: SubNESHawk movies (several inputs per frame) cannot be imported")
            return _read_bk2_log(z.read(names["input log.txt"]).decode())
    if data.startswith(b"version"):
        return _read_fm2(data)
    if b"LogKey:" in data[:3000]:
        return _read_bk2_log(data.decode())
    return _read_inp(data.decode())


# ---- writing
def write_inp(path, run):
    with open(path, "w") as f:
        for p1, p2, flag in run:
            f.write(f"{p1:02x} {p2:02x}{' ' + flag if flag else ''}\n")


def _write_fm2(path, run, rom, author, name):
    def pad(v):
        return "".join(ch if v & (0x80 >> i) else "." for i, ch in enumerate(FM2_CHARS))

    head = [
        "version 3", "emuVersion 22020", "rerecordCount 0", "palFlag 0", "romFilename " + name,
        "romChecksum base64:" + base64.b64encode(hashlib.md5(rom[16:]).digest()).decode(),
        "guid 00000000-0000-0000-0000-000000000000", "fourscore 0", "microphone 0", "port0 1", "port1 1",
        "port2 0", "FDS 0", "NewPPU 0", "comment author " + author,
    ]
    lines = [f"|{ {'R': 1, 'P': 2}.get(f, 0) }|{pad(x)}|{pad(y)}||" for x, y, f in run]
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(head + lines) + "\n")


def _write_bk2(path, run, rom, author, name):
    def pad(v):
        return "".join(ch if v & b else "." for ch, b in zip(BK2_CHARS, BK2_ORDER))

    def keys(k):
        return "|".join(f"P{k} {b}" for b in "Up Down Left Right Start Select B A".split())

    mapper = rom[6] >> 4 | rom[7] & 0xF0
    head = [
        "MovieVersion BizHawk v2.0.0", "Author " + author, "emuVersion Version 2.11.1",
        "OriginalEmuVersion Version 2.11.1", "Platform NES", "GameName " + name,
        "SHA1 " + hashlib.sha1(rom).hexdigest().upper(),
        "BoardName " + BK2_BOARDS.get(mapper, f"mapper{mapper}"), "Core NesHawk", "rerecordCount 0",
    ]
    sync = {"o": {
        "$type": "BizHawk.Emulation.Cores.Nintendo.NES.NES+NESSyncSettings, BizHawk.Emulation.Cores",
        "BoardProperties": {}, "RegionOverride": 0,
        "Controls": {"Famicom": False, "NesLeftPort": "ControllerNES", "NesRightPort": "ControllerNES",
                     "FamicomExpPort": "UnpluggedFam"},
        "InitialWRamStatePattern": None,
        "VSDipswitches": {f"Dip_Switch_{k}": False for k in range(1, 9)},
    }}
    system = {"": "..", "R": ".r", "P": "P."}
    log = ["[Input]", f"LogKey:#Power|Reset|#{keys(1)}|#{keys(2)}|"]
    log += [f"|{system[f]}|{pad(x)}|{pad(y)}|" for x, y, f in run] + ["[/Input]"]
    files = (
        ("Header.txt", "\n".join(head) + "\n"), ("Comments.txt", "\n"), ("Subtitles.txt", "\n"),
        ("SyncSettings.json", json.dumps(sync, separators=(",", ":")) + "\n"),
        ("Input Log.txt", "\n".join(log) + "\n"),
    )
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for file, text in files:
            z.writestr(file, text)


def write(path, run, rom_path=None, author="anonymous", name=None):
    if path.endswith(".inp"):
        return write_inp(path, run)
    with open(rom_path, "rb") as f:
        rom = f.read()
    name = name or os.path.splitext(os.path.basename(rom_path))[0]
    if path.endswith(".fm2"):
        return _write_fm2(path, run, rom, author, name)
    if path.endswith(".bk2"):
        return _write_bk2(path, run, rom, author, name)
    raise SystemExit(f"{path}: use a name that ends in .bk2, .fm2 or .inp")
