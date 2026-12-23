#!/usr/bin/env python3
"""[new file] [PS2] The games folder with a library that takes a while to read: how far the scan
is, a client closed in the middle, OPL's DVD folder chosen without the CD one,
the window to choose a folder, and the numbers for OPL's list afterwards."""
import json, os, re, shutil, signal, socket, subprocess, sys, tempfile, time, urllib.parse, urllib.request

from disc_image import iso
from ps2_env import OURS, HERE, free_port

tmp = tempfile.mkdtemp(); ps2 = tmp + "/my PS2 игры"
for d in ("/DVD", "/CD"):
    os.makedirs(ps2 + d)
for i in range(100):
    open(f"{ps2}/DVD/Game {i:03d}.iso", "wb").write(iso(f"SLUS_201.{i:02d}", i)[:150 * 2048])
for i in range(12):
    open(f"{ps2}/CD/Disc {i:02d}.iso", "wb").write(iso(f"SLUS_300.{i:02d}", 200 + i)[:150 * 2048])
ui, web = free_port(socket.SOCK_STREAM), free_port(socket.SOCK_STREAM)
direct = urllib.request.build_opener(urllib.request.ProxyHandler({}))
bad = 0


def check(what, ok, more=""):
    global bad
    bad += not ok
    print("ok   " if ok else "WRONG", what, flush=True)
    if not ok: print(str(more)[-2500:])         # noqa: E701


def get():
    return json.loads(direct.open(f"http://127.0.0.1:{ui}/games", timeout=10).read())


def post(path, **form):
    return json.loads(direct.open(f"http://127.0.0.1:{ui}{path}", urllib.parse.urlencode(form).encode(), timeout=10).read())


def until(what, seconds=60):
    end = time.time() + seconds
    while time.time() < end:
        g = get()
        if what(g):
            return g
        time.sleep(0.1)
    raise SystemExit(f"WRONG waited too long: {json.dumps(g)[:300]}")


class Client:
    def __init__(self, ms=0, **more):
        self.env = {**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}", "BROWSER": "true",
                    "XERABORA_TEST_SCAN_MS": str(ms), **more}

    def __enter__(self):
        self.log = open(tmp + "/log", "w")
        self.p = subprocess.Popen([OURS, "--server", "--no-sound", "--user", "tester", "--password", "x", "--port", "0", "--wii-port", "0", "--ui-port", str(ui)],
                                  env=self.env, stdout=self.log, stderr=subprocess.STDOUT)
        for _ in range(50):
            try:
                get(); return self
            except OSError:
                time.sleep(0.1)

    def __exit__(self, *a):
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGTERM); self.p.wait(20)

    def read(self):
        """How many images it has read, not remembered."""
        return len(re.findall(r"games: .*, hash ", open(tmp + "/log").read()))


ra = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_ra.py"), str(web)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(0.7)
try:
    with Client(ms=120) as c:
        check("no folder at first", get()["dir"] == "" and get()["suggest"] == "")
        post("/games/dir", dir=ps2 + "/DVD/")
        g = until(lambda g: g["done"] >= 10)
        check(f"it says how far it is: {g['done']} of {g['total']}", g["scanning"] and g["total"] == 100, g)
        check(f"and names the folder above: {g['suggest']}", g["suggest"] == ps2, g)
        until(lambda g: g["done"] >= 60)
        c.p.kill(); c.p.wait()                  # not even a chance to tidy up
        first = c.read()
    with Client(ms=20) as c:
        g = until(lambda g: not g["scanning"] and g["note"])
        check(f"closed after {first}, the next start read the other {c.read()}: {g['note'].split(',')[0]}",
              len(g["games"]) == 100 and c.read() < 100 and c.read() >= 100 - first and all(x["hash"] for x in g["games"]), g["note"])
        post("/games/dir", dir=g["suggest"])
        time.sleep(0.5)
        g = until(lambda g: not g["scanning"] and "112" in g["note"])
        seen = {x["rel"]: x["dvd"] for x in g["games"]}
        check("the folder above: only the 12 of the CD folder were read, and nothing is suggested",
              len(re.findall(r"games: CD/.*, hash ", open(tmp + "/log").read())) == 12 and not re.findall(r"games: DVD/.*, hash ", open(tmp + "/log").read()) and g["suggest"] == "",
              open(tmp + "/log").read())
        check("CD and DVD are told apart", seen["CD/Disc 03.iso"] is False and seen["DVD/Game 003.iso"] is True, list(seen.items())[:3])
    with Client() as c:
        g = until(lambda g: not g["scanning"] and g["note"])
        check(f"the next start reads nothing again: {c.read()}", c.read() == 0 and len(g["games"]) == 112)
        os.remove(ps2 + "/CD/Disc 03.iso"); post("/games/rescan"); time.sleep(0.5)
        g = until(lambda g: not g["scanning"] and "111" in g["note"])
        check("one that is gone goes", len(g["games"]) == 111)
    os.rename(ps2, ps2 + " away")                # its drive is not connected
    with Client() as c:
        g = until(lambda g: "not there" in g["note"])
        check("the folder is not there: the list stays", len(g["games"]) == 111 and not g["scanning"], g["note"])
        os.rename(ps2 + " away", ps2); post("/games/rescan"); time.sleep(0.5)
        g = until(lambda g: not g["scanning"] and "111" in g["note"])
        check(f"back again: nothing is read again: {c.read()}", c.read() == 0 and len(g["games"]) == 111)
    pick = lambda what: {"XERABORA_TEST_PICK": f"sleep 1; {what}"}      # noqa: E731
    with Client(**pick(f"echo '{ps2}/CD/'")) as c:
        r = post("/games/pick"); g = get()
        check("the window opens, and the page goes on", r["ok"] and g["picking"] and g["canpick"] and g["dir"] == ps2, g)
        post("/games/pick")
        g = until(lambda g: not g["picking"] and g["dir"] == ps2 + "/CD")
        check("the folder chosen is taken", True)
    with Client(**pick("true")) as c:
        post("/games/pick"); g = until(lambda g: not g["picking"])
        check("closed without a choice: as it was, and remembered", g["dir"] == ps2 + "/CD", g)
    with Client(**pick("sleep 20")) as c:
        post("/games/pick"); time.sleep(1); t = time.time(); c.p.send_signal(signal.SIGTERM); c.p.wait(30)
        check(f"ends with the window open: {time.time() - t:.1f} s", time.time() - t < 8)
    with Client(DISPLAY="", WAYLAND_DISPLAY="") as c:
        check("no window on this computer: no button", get()["canpick"] is False and post("/games/pick")["ok"] is False)
finally:
    ra.kill()
shutil.rmtree(tmp)
sys.exit(1 if bad else 0)
