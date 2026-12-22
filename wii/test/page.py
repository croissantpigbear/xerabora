#!/usr/bin/env python3
"""[new file] [PS2] The page must not hold up the console. A stand-in Web API that takes
1.3 seconds an answer, a page that asks for a game, a browser that opens
connections and says nothing on them, and a console that asks all the while:
how long does the client leave it without an answer?"""
import json, os, signal, socket, subprocess, sys, tempfile, threading, time, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from ps2_env import HASH, OURS, HERE, ask, free_port

asked, together, most = [], 0, 0


class Api(BaseHTTPRequestHandler):
    def do_GET(self):
        global together, most
        asked.append(self.path.split("?")[0].split("/")[-1])
        together += 1; most = max(most, together)
        time.sleep(1.3)
        together -= 1
        b = b"[]" if "GameList" in self.path else b'{"ID":9999,"Title":"Fake Galaxy","ConsoleID":21,"User":"tester","Achievements":{}}'
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)

    def log_message(self, *a): pass


api = ThreadingHTTPServer(("127.0.0.1", 0), Api)
threading.Thread(target=api.serve_forever, daemon=True).start()
direct = urllib.request.build_opener(urllib.request.ProxyHandler({}))
tmp = tempfile.mkdtemp()
web, ui, udp = free_port(socket.SOCK_STREAM), free_port(socket.SOCK_STREAM), free_port(socket.SOCK_DGRAM)
env = {**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}",
       "XERABORA_TEST_WEB": f"http://127.0.0.1:{api.server_port}/API/", "BROWSER": "true"}
subprocess.run([OURS, "--user", "tester", "--api-key", "k" * 32], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
ra = subprocess.Popen([sys.executable, os.path.join(HERE, "fake_ra.py"), str(web)], stdout=subprocess.DEVNULL,
                      stderr=subprocess.DEVNULL, env={**os.environ, "CONSOLE": "21"})
time.sleep(0.7)
p = subprocess.Popen([OURS, "--no-sound", "--user", "tester", "--password", "x", "--port", str(udp), "--wii-port", "0", "--ui-port", str(ui)],
                     env=env, stdout=open(tmp + "/log", "w"), stderr=subprocess.STDOUT)
bad = 0


def check(what, ok):
    global bad
    bad += not ok
    print("ok   " if ok else "WRONG", what, flush=True)


try:
    time.sleep(1.5)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); s.settimeout(0.25)
    me = f"127.0.0.1 {s.getsockname()[1]}"

    def silence(seconds):
        start = last = time.time(); worst = 0
        while time.time() - start < seconds:
            s.sendto(f"RAP1 {me}".encode(), ("127.0.0.1", udp))
            try:
                s.recv(4096); worst = max(worst, time.time() - last); last = time.time()
            except socket.timeout:
                pass
            time.sleep(0.02)
        return max(worst, time.time() - last)

    got = {}

    def get(path):
        t = time.time()
        got[path] = (json.loads(direct.open(f"http://127.0.0.1:{ui}{path}", timeout=60).read()), time.time() - t)

    quiet = silence(2)
    check(f"nothing going on: {quiet:.2f} s at most without an answer", quiet < 0.3)
    paths = ["/game?id=9999", "/library", "/profile", "/boards?id=9999", "/comments?id=1"]
    ts = [threading.Thread(target=get, args=(x,)) for x in paths]
    for t in ts: t.start()
    worst = silence(2)
    get("/state")
    check(f"the page's own state meanwhile: {got['/state'][1]:.2f} s", got["/state"][1] < 0.5)
    worst = max(worst, silence(11))
    for t in ts: t.join(30)
    check(f"the page asks for five things at once: {worst:.2f} s", worst < 0.3)
    check(f"and gets them all: {len(got) - 1} of 5, the Web API asked {len(asked)} times, {most} at a time",
          len(got) == 6 and most == 1 and got["/game?id=9999"][0]["title"] == "Fake Galaxy" and got["/profile"][0]["user"] == "tester")
    n = len(asked)
    get("/profile")
    check("a second time from memory", len(asked) == n and got["/profile"][1] < 0.5)
    idle = [socket.create_connection(("127.0.0.1", ui)) for _ in range(20)]
    worst = silence(5)
    check(f"a browser opens 20 connections and says nothing: {worst:.2f} s", worst < 0.3)
    slow = socket.create_connection(("127.0.0.1", ui)); time.sleep(0.5)
    slow.sendall(b"GET /state HTTP/1.1\r\nHost: x\r\n\r\n"); slow.settimeout(3)
    check("one that speaks after half a second is answered", slow.recv(15).startswith(b"HTTP/1.1 200"))
    threading.Thread(target=lambda: direct.open(f"http://127.0.0.1:{ui}/game?id=77", timeout=60).read(), daemon=True).start()
    time.sleep(0.5)
finally:
    t = time.time(); p.send_signal(signal.SIGTERM); code = p.wait(20); ra.kill(); ra.wait()
check(f"stopped in the middle of a request: exit code {code}, {time.time() - t:.1f} s", code == 0)
sys.exit(1 if bad else 0)
