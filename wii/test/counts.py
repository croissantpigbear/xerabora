#!/usr/bin/env python3
"""[new file] [PS2] "RA 12/76" in OPL's games list: the part of OPL that asks, the real
client, and stand-ins for RetroAchievements' two servers.

    counts.py OPL_SOURCE"""
import json, os, signal, socket, subprocess, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

from ps2_env import OURS, HERE, ask, free_port

N = 700                                         # games the client knows
serial = lambda i: f"SLUS_{200 + i // 100:03d}.{i % 100:02d}"      # noqa: E731
md5 = lambda i: f"{i:032x}"                     # noqa: E731
total = lambda i: 20 + i % 300                  # noqa: E731
got = {i: (i * 7) % total(i) for i in range(0, N, 2)}               # every other one was played, 0 for the first
state = {"slow": 1.0, "down": False}
seen = []


class Api(BaseHTTPRequestHandler):
    def do_GET(self):
        u = urlparse(self.path); q = parse_qs(u.query); name = u.path.split("/")[-1]
        seen.append(name)
        time.sleep(state["slow"])
        if name == "API_GetUserCompletionProgress.php":
            o = int(q.get("o", ["0"])[0])
            # 900 of other consoles too, so that it takes three pages
            rows = [{"GameID": 50000 + i, "ConsoleID": 7, "MaxPossible": 5, "NumAwarded": 1, "NumAwardedHardcore": 0} for i in range(900)] + \
                   [{"GameID": 1000 + i, "ConsoleID": 21, "MaxPossible": total(i), "NumAwarded": n, "NumAwardedHardcore": n // 2} for i, n in got.items()]
            out = {"Count": 500, "Total": len(rows), "Results": rows[o:o + 500]}
        elif name == "API_GetGameList.php":
            out = [{"Title": f"Game {i}", "ID": 1000 + i, "NumAchievements": total(i)} for i in range(N)]
        else:
            out = {}
        b = json.dumps(out).encode()
        self.send_response(503 if state["down"] else 200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)

    def log_message(self, *a): pass


bad = 0


def check(what, ok, more=""):
    global bad
    bad += not ok
    print("ok   " if ok else "WRONG", what, flush=True)
    if not ok: print(more)                      # noqa: E701


tmp = tempfile.mkdtemp()
src = open(os.path.join(sys.argv[1], "src", "ranet.c")).read()
a = src.index('/* ---- [FORK] "RA 12/76" in the games list'); b = src.index("int raAskPatchKinds(", a)
open(tmp + "/counts_opl.inc", "w").write(src[a:b])
subprocess.run(["gcc", "-Wall", "-O1", "-fsanitize=address,undefined", "-I", tmp, os.path.join(HERE, "ps2_console", "counts.c"), "-o", tmp + "/counts"], check=True)
json.dump({md5(i): 1000 + i for i in range(N)}, open(tmp + "/hashes", "w"))
os.makedirs(tmp + "/xerabora")
with open(tmp + "/xerabora/games", "w") as f:
    for i in reversed(range(N)):
        f.write(f"{serial(i)} {md5(i)}\n")
    f.write("SLUS_999.99 " + "f" * 32 + "\n")   # a game RetroAchievements does not know

api = ThreadingHTTPServer(("127.0.0.1", 0), Api)
threading.Thread(target=api.serve_forever, daemon=True).start()
web, udp = free_port(socket.SOCK_STREAM), free_port(socket.SOCK_DGRAM)
env = {**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}",
       "XERABORA_TEST_WEB": f"http://127.0.0.1:{api.server_port}/API/"}


def menu(*serials):
    p = subprocess.run([tmp + "/counts", str(udp), *serials], capture_output=True, text=True)
    first, *rows = p.stdout.splitlines()
    return first, dict(r.split(" ", 1) for r in rows), p.stderr


class Client:
    def __enter__(self):
        self.ra = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_ra.py"), str(web)], stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL, env={**os.environ, "CONSOLE": "21", "HASHES": tmp + "/hashes"})
        time.sleep(0.7)
        self.p = subprocess.Popen([OURS, "--no-ui", "--no-sound", "--user", "tester", "--password", "x", "--port", str(udp), "--wii-port", "0"],
                                  env=env, stdout=open(tmp + "/log", "w"), stderr=subprocess.STDOUT)
        time.sleep(1)
        return self

    def __exit__(self, *a):
        self.p.send_signal(signal.SIGTERM); self.code = self.p.wait(20); self.ra.kill(); self.ra.wait()


want = lambda i: f"RA {got.get(i, 0)}/{total(i)}"      # noqa: E731
with Client():
    first, rows, err = menu(serial(0), serial(1))
    check(f"no Web API key: {rows}", set(rows.values()) == {"-"}, first + err)
subprocess.run([OURS, "--user", "tester", "--api-key", "k" * 32], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
with Client() as c:
    first, rows, err = menu(*map(serial, range(N)), "SLUS_999.99", "SLUS_000.00", "SCES_123.45", "ELF", "A name longer than any serial.elf")
    wrong = {s: r for i in range(N) for s, r in [(serial(i), rows[serial(i)])] if r != want(i)}
    check(f"{N} games, played and not: {first}, e.g. {serial(6)} {rows[serial(6)]}", not wrong and first.startswith(f"{N} games"), str(wrong)[:500] + err)
    check("nothing for what is no game or not known", {rows[k] for k in ("SLUS_999.99", "SLUS_000.00", "SCES_123.45", "ELF")} == {"-"})
    n = len(seen)
    first, rows, _ = menu(serial(8))
    check(f"again at once: {first}, RetroAchievements asked {len(seen) - n} times more", len(seen) == n and rows[serial(8)] == want(8))
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.3)
    for text in (b"RAN1 99", b"RAN1 -1", b"RAN1 x", b"RAN1 "):
        s.sendto(text, ("127.0.0.1", udp))
    first, rows, _ = menu(serial(9))
    check("odd questions do no harm", rows[serial(9)] == want(9))
log = open(tmp + "/log").read()
check(f"the client ends with {c.code}", c.code == 0, log)
state["down"] = True
with Client():
    first, rows, _ = menu(serial(8))
    check(f"the Web API is down: {rows}, not 0", rows[serial(8)] == "-", first)
sys.exit(1 if bad else 0)
