"""MCP server: "mos mcp" offers mochiOnSpeed as tools to AI assistants (Model Context Protocol, over stdin and stdout).

Every tool runs the normal mos command, so an assistant can do exactly what you can do in the terminal.
"""
import base64
import json
import os
import re
import signal
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MOS = [sys.executable, os.path.join(ROOT, "mos")]
VERSIONS = ("2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05")
LIMIT = 20000  # characters per answer
jobs = {}      # game -> (process, log file, what)


def text(s):
    s = s.strip() or "done"
    if len(s) > LIMIT:
        s = s[:LIMIT // 2] + "\n... (shortened) ...\n" + s[-LIMIT // 2:]
    return {"type": "text", "text": s}


def mos(*args, timeout=600):
    """run a mos command -> its output. Problems become an error that the assistant can read"""
    try:
        r = subprocess.run(MOS + [str(a) for a in args], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, errors="replace", timeout=timeout, cwd=ROOT)
    except subprocess.TimeoutExpired:
        raise Problem(f"stopped after {timeout} seconds")
    if r.returncode:
        raise Problem(r.stdout)
    return r.stdout


class Problem(Exception):
    pass


def folder(game):
    if not re.fullmatch(r"[\w-]+", game or ""):
        raise Problem("game: use letters, digits, - and _")
    path = os.path.join(ROOT, "games", game)
    if not os.path.isdir(path):
        raise Problem(f'there is no game "{game}"')
    return path


def full(path):
    return os.path.abspath(os.path.expanduser(path))


def picture(game, run, frames):
    out = os.path.join(folder(game), "work", "mcp.png")
    said = mos("picture", game, run, frames, out)
    with open(out, "rb") as f:
        data = base64.b64encode(f.read()).decode()
    return [text(said), {"type": "image", "data": data, "mimeType": "image/png"}]


# ---------------------------------------------------------------- long jobs
def start_job(game, what, args):
    if game in jobs and jobs[game][0].poll() is None:
        raise Problem(f"{jobs[game][2]} is still running for {game}. Use progress or stop")
    log = os.path.join(folder(game), "work", "job.log")
    os.makedirs(os.path.dirname(log), exist_ok=True)
    with open(log, "w") as f:
        p = subprocess.Popen(MOS + args, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT,
                             start_new_session=True, cwd=ROOT, env=dict(os.environ, PYTHONUNBUFFERED="1"))
    jobs[game] = (p, log, what)


def progress(game, wait=0):
    if game not in jobs:
        return [text(mos("status", game))]
    p, log, what = jobs[game]
    try:
        p.wait(max(0, min(float(wait), 50)))
    except subprocess.TimeoutExpired:
        pass
    code = p.poll()
    state = "still running" if code is None else "finished" if code == 0 else f"ended without success (code {code})"
    lines = open(log, errors="replace").read().splitlines()
    return [text(f"{what}: {state}\n" + "\n".join(lines[-25:]))]


def stop(game):
    if game in jobs and jobs[game][0].poll() is None:
        os.killpg(jobs[game][0].pid, signal.SIGTERM)
        jobs[game][0].wait()
        return [text("stopped. A search can go on later with options: resume")]
    return [text("nothing is running")]


# ---------------------------------------------------------------- the tools
def t_guide(a):
    return [text(open(os.path.join(ROOT, "AGENTS.md")).read()), text(open(os.path.join(ROOT, "docs/GUIDE.md")).read())]


def t_config(a):
    path = os.path.join(folder(a["game"]), "game.cfg")
    if "content" not in a:
        return [text(open(path).read())]
    old = open(path).read()
    with open(path, "w") as f:
        f.write(a["content"])
    try:
        said = mos("test-config", a["game"])
    except Problem as e:
        with open(path, "w") as f:
            f.write(old)
        raise Problem(f"not saved, the old game.cfg is still there:\n{e}")
    with open(path + ".old", "w") as f:
        f.write(old)
    return [text("saved. " + said)]


def t_try(a):
    args = ["try", a["game"], a["inputs"], "after=" + a.get("after", "start.inp")] + a.get("addresses", [])
    if a.get("save"):
        args.append("save=" + a["save"])
    out = [text(mos(*args))]
    if a.get("picture", True):
        out += picture(a["game"], "work/try.inp", a.get("frames", "last"))[1:]
    return out


def t_search(a):
    start_job(a["game"], "search", ["search", a["game"]] + ([a["part"]] if a.get("part") else []) + a.get("options", "").split())
    return progress(a["game"], a.get("wait", 20))


def t_fast(a):
    start_job(a["game"], "fast", ["fast", a["game"]])
    return progress(a["game"], a.get("wait", 45))


def t_notes(a):
    path = os.path.join(folder(a["game"]), "NOTES.md")
    if a.get("add"):
        with open(path, "a") as f:
            f.write(a["add"].rstrip() + "\n")
    return [text(open(path).read() if os.path.exists(path) else "no notes yet")]


S, I, F = {"type": "string"}, {"type": "integer"}, {"type": "boolean"}
GAME = dict(S, description="name of the project (folder in games/)")
RUN = dict(S, description='a file like "start.inp", the name of a finished part, or "best"')


def tool(name, about, does, need=(), reads=False, **fields):
    return name, does, {"name": name, "description": about, "annotations": {"readOnlyHint": reads, "openWorldHint": False},
                        "inputSchema": {"type": "object", "properties": fields, "required": list(need)}}


TOOLS = [
    tool("guide", "How to find a fast run with these tools. Read this first.", t_guide, reads=True),
    tool("games", "All projects: parts, results, and what to do next.", lambda a: [text(mos("status"))], reads=True),
    tool("new_game", "Start a project from a ROM file the user has, and best a movie (.fm2 .bk2 .fcm .inp) that plays to where the "
         "search should begin.", lambda a: [text(mos("new", a["game"], full(a["rom"]), *([full(a["movie"])] if a.get("movie") else [])))],
         ("game", "rom"), game=GAME, rom=dict(S, description="complete path of the .nes file"), movie=dict(S, description="complete path of the movie")),
    tool("config", "Read game.cfg, or replace it with new content. New content is compiled as a test and only saved when it works.",
         t_config, ("game",), game=GAME, content=dict(S, description="the complete new file; leave it out to read")),
    tool("guess", "Finds the likely addresses of position, speed, height and counters by pressing buttons at the end of a run.",
         lambda a: [text(mos("guess", a["game"], a.get("run", "start.inp")))], ("game",), True, game=GAME, run=RUN),
    tool("try_inputs", 'Play inputs written as text, for example "R+B 60, R+A+B 20, none 5" (buttons, then frames), and see the '
         "picture and the values from game.cfg.", t_try, ("game", "inputs"), game=GAME, inputs=S,
         after=dict(S, description='run to play before, default "start.inp"; "none" = from power-on'),
         addresses={"type": "array", "items": S, "description": 'also show these addresses at the end, in hex, like "86"'},
         save=dict(S, description='keep the whole run under this name, for example "start.inp"'),
         picture=F, frames=dict(S, description='frames to show: "last" (default), "100,200" or "100-400/50"')),
    tool("values", "The let values, score, goal and dead from game.cfg along a run. Use it to test a game.cfg before a search.",
         lambda a: [text(mos("values", a["game"], a.get("run", "best"), *[f"{k}={a[k]}" for k in ("from", "to", "every", "part") if k in a]))],
         ("game",), True, game=GAME, run=RUN, every=I, to=I, part=S, **{"from": I}),
    tool("find", "Which RAM addresses go up, down, stay the same or change between two frames of a run?",
         lambda a: [text(mos("find", a["game"], a["run"], a["from"], a["to"], a["how"], a.get("min", 1)))],
         ("game", "run", "from", "to", "how"), True, game=GAME, run=RUN, to=I,
         how={"type": "string", "enum": ["up", "down", "same", "change"]}, min=I, **{"from": I}),
    tool("watch", "Print addresses whenever one of them changes during a run.",
         lambda a: [text(mos("watch", a["game"], a["run"], *a["addresses"], *([f"every={a['every']}"] if a.get("every") else [])))],
         ("game", "run", "addresses"), True, game=GAME, run=RUN, every=I, addresses={"type": "array", "items": S, "description": "in hex"}),
    tool("picture", "See one or several frames of a run in one picture (rows from left to right).",
         lambda a: picture(a["game"], a["run"], a["frames"]), ("game", "run", "frames"), True, game=GAME, run=RUN,
         frames=dict(S, description='"300", "last", "100,200" or "100-400/50"')),
    tool("fast", "Translate the game once, the emulator then runs 3 to 20 times faster. Can take minutes.", t_fast, ("game",),
         game=GAME, wait=I),
    tool("search", "Start the search from game.cfg in the background and show the first lines of its log.", t_search, ("game",),
         game=GAME, part=dict(S, description="only this part; default: all parts one after the other"),
         options=dict(S, description='for example "w=50000 t=8 mem=2000" or "resume"'), wait=dict(I, description="seconds, up to 50")),
    tool("progress", "The end of the log of a running or finished job.", lambda a: progress(a["game"], a.get("wait", 0)),
         ("game",), True, game=GAME, wait=dict(I, description="wait for the end, up to 50 seconds")),
    tool("stop", "Stop the running job of a game.", lambda a: stop(a["game"]), ("game",), game=GAME),
    tool("check", "Replay a result in different ways and test the goal. Do this before you report a result.",
         lambda a: [text(mos("check", a["game"], a.get("run", "best")))], ("game",), True, game=GAME, run=RUN),
    tool("export", "Write a movie for BizHawk (.bk2) or FCEUX (.fm2) into the folder of the game.",
         lambda a: [text(mos("export", a["game"], a.get("run", "best"), os.path.join("games", a["game"], os.path.basename(a["file"]))))],
         ("game", "file"), game=GAME, run=RUN, file=dict(S, description='for example "run.bk2"')),
    tool("notes", "Read or extend the notes of a game: what was tried, what worked, what did not.", t_notes, ("game",), game=GAME,
         add=dict(S, description="text to add; leave it out to read")),
]
BY_NAME = {name: does for name, does, _ in TOOLS}


def answer(method, params):
    if method == "initialize":
        asked = params.get("protocolVersion")
        return {"protocolVersion": asked if asked in VERSIONS else VERSIONS[0], "capabilities": {"tools": {}},
                "serverInfo": {"name": "mochiOnSpeed", "version": "1.1.0"},
                "instructions": "Finds fast NES speedruns by searching. Call guide first."}
    if method == "ping":
        return {}
    if method == "tools/list":
        return {"tools": [t for _, _, t in TOOLS]}
    if method == "tools/call":
        does = BY_NAME.get(params.get("name"))
        if not does:
            raise LookupError(f"unknown tool {params.get('name')}")
        try:
            return {"content": does(params.get("arguments") or {}), "isError": False}
        except KeyError as e:
            return {"content": [text(f"{e} is missing")], "isError": True}
        except (Problem, OSError, ValueError, TypeError) as e:
            return {"content": [text(str(e))], "isError": True}
    raise LookupError(f"unknown method {method}")


def serve():
    def send(message):
        sys.stdout.write(json.dumps({"jsonrpc": "2.0", **message}) + "\n")
        sys.stdout.flush()

    try:
        for line in sys.stdin:
            if not line.strip():
                continue
            try:
                m = json.loads(line)
            except ValueError:
                send({"id": None, "error": {"code": -32700, "message": "this is not JSON"}})
                continue
            if not isinstance(m, dict) or "method" not in m or "id" not in m:
                continue  # notifications need no answer
            try:
                send({"id": m["id"], "result": answer(m["method"], m.get("params") or {})})
            except LookupError as e:
                send({"id": m["id"], "error": {"code": -32601, "message": str(e)}})
            except Exception as e:
                send({"id": m["id"], "error": {"code": -32603, "message": f"{type(e).__name__}: {e}"}})
    except KeyboardInterrupt:
        pass
    finally:
        for game in jobs:
            stop(game)
