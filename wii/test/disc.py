#!/usr/bin/env python3
"""[new file] USB Loader GX RA saying which disc it starts (WBK1), and what
the client makes of it, with fake_ra.py's one game:

    make -C client && python3 wii/test/disc.py"""
import os, signal, socket, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = os.path.join(HERE, "..", "..", "client", "xerabora")
USA, EUR = "0123456789abcdef0123456789abcdef", "fedcba9876543210fedcba9876543210"   # fake_ra.py's
OLD = "11111111111111111111111111111111"


def port(kind):
    with socket.socket(socket.AF_INET, kind) as s:
        s.bind(("127.0.0.1", 0)); return s.getsockname()[1]


def ask(s, to, gid, h, rev=0, whole=1, title="FAKE GALAXY"):
    s.sendto(struct.pack(">4sI8sII16s64s64s", b"WBK1", 1, gid.encode(), rev, whole, bytes.fromhex(h), title.encode(), title.encode()), to)
    waited = False
    while True:
        a = s.recv(2048); assert a[:4] == b"WBV1" and a[8:14] == gid.encode()
        state, game = struct.unpack(">II", a[16:24])
        if state: return state, game, a[24:].split(b"\0")[0].decode(), waited
        waited = True


def run(key):
    web, wii, ps2 = port(socket.SOCK_STREAM), port(socket.SOCK_DGRAM), port(socket.SOCK_DGRAM)
    with tempfile.TemporaryDirectory() as tmp:
        procs = [subprocess.Popen([sys.executable, "-u", os.path.join(HERE, "fake_ra.py"), str(web)], stdout=subprocess.DEVNULL)]
        time.sleep(0.7)
        env = {**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}", "XERABORA_TEST_WEB": f"http://127.0.0.1:{web}/API/"}
        args = [CLIENT, "--no-ui", "--user", "tester", "--password", "x", "--port", str(ps2), "--wii-port", str(wii), "--game", f"RMGE01={OLD}"]
        log = open(os.path.join(tmp, "log"), "w+")
        if key: subprocess.run([CLIENT, "--user", "tester", "--api-key", "k"], stdout=log, stderr=log, env=env, timeout=20)
        procs.append(subprocess.Popen(args, stdout=log, stderr=log, env=env)); time.sleep(1.5)
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(40); to = ("127.0.0.1", wii)
        hash_of = lambda gid: dict(l.split()[:2] for l in open(os.path.join(tmp, "xerabora", "games"))).get(gid)
        def want(what, got, state, h, gid="RMGE01"):
            ok = got[0] == state and hash_of(gid) == h
            print(f"{'ok   ' if ok else 'WRONG'} {what}: state {got[0]}, {hash_of(gid)}" + (f" ({got[2]})" if got[2] else "")); bad.append(not ok)
        if not key:
            want("no Web API key, a trimmed image: what was known stays", ask(s, to, "RMGE01", "22" * 16, whole=0), 5, OLD)
            want("no Web API key, a whole one: its own hash", ask(s, to, "RMGE01", "22" * 16), 5, "22" * 16)
        else:
            want("a disc RA knows", ask(s, to, "RMGE01", USA), 1, USA)
            again = ask(s, to, "RMGE01", USA)
            want("again, without asking RA" + (" (ASKED)" if again[3] else ""), again, 1, USA); bad.append(again[3])
            want("the same disc, trimmed", ask(s, to, "RMGE01", "33" * 16, whole=0), 2, USA)
            want("the same disc, changed", ask(s, to, "RMGE01", "44" * 16), 6, "44" * 16)
            want("another revision", ask(s, to, "RMGE01", "55" * 16, rev=1), 3, "55" * 16)
            want("another region RA knows", ask(s, to, "RMGP01", EUR), 1, EUR, "RMGP01")
            want("a region RA has not", ask(s, to, "RMGK01", "66" * 16, whole=0), 3, "66" * 16, "RMGK01")
            want("a game without a set", ask(s, to, "RZZE01", "77" * 16, title="Nobody Knows"), 4, "77" * 16, "RZZE01")
            s.sendto(b"WBK1" + b"\0" * 200, to); s.sendto(b"WBK1\0\0", to)      # junk: no answer, no harm
            want("after junk", ask(s, to, "RMGE01", USA), 1, USA)
        for p in procs: p.send_signal(signal.SIGTERM); p.wait(5)
        if any(bad) and "-v" in sys.argv: log.seek(0); print(log.read())


bad = []
run(True); run(False)
sys.exit(any(bad))
