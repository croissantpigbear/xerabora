#!/usr/bin/env python3
"""[new file] The Wii side end to end, with no Wii and no account: a stand-in
RetroAchievements server (fake_ra.py), the client, and a stand-in Wii
(fake_wii.py) that moves pointers and values on a schedule. Every
achievement of the test set but one must unlock; number 8 must be refused.

    make -C client && python3 wii/test/run.py [plain|big|chains|drop|loss ...] [-v]

With no name, every run but "loss" (5% of the packets lost: an achievement
that is true for one frame may then be missed, as on a real network)."""
import os, random, re, signal, socket, struct, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = os.path.join(HERE, "..", "..", "client", "xerabora")
HASH = "0123456789abcdef0123456789abcdef"
RUNS = {                        # name: (frames, server's settings, Wii's settings)
    "plain": (3700, {}, {}),
    "big": (3700, {"BYTES": "5000"}, {}),          # more addresses than Super Smash Bros. Brawl's set
    "chains": (3700, {"NODES": "2720"}, {}),       # as many pointer chains as fit
    "drop": (4300, {}, {"DROP": "2000"}),          # the network dies at frame 2000 and comes back
    "revision": (3700, {}, {}),    # the remembered IOS_IoctlvAsync is that of another version of the disc
    "own": (3700, {}, {"OWN": "1"}),               # USB Loader GX RA brought the agent itself
    "loss": (3700, {}, {"LOSS": "0.05"}),
}


def free_port(kind):
    s = socket.socket(socket.AF_INET, kind)
    s.bind(("127.0.0.1", 0))
    n = s.getsockname()[1]
    s.close()
    return n


def remembered(tmp):
    """What the client saved from an earlier version of the same game:
    the fingerprint fake_wii.py's function has, and a wrong address."""
    random.seed(7)
    fn = b"".join(struct.pack(">I", random.getrandbits(32) & 0x7FFFFFFF | 0x7C000000) for _ in range(57))
    os.makedirs(os.path.join(tmp, "xerabora"), exist_ok=True)
    with open(os.path.join(tmp, "xerabora", "wii"), "w") as f:
        f.write(f"ref {fn.hex()}\nioctlv SMNE01 8053a200\n")


def run(name):
    frames, server_env, wii_env = RUNS[name]
    web, wii, ps2 = free_port(socket.SOCK_STREAM), free_port(socket.SOCK_DGRAM), free_port(socket.SOCK_DGRAM)
    procs = []
    game = "SMNE01" if name == "revision" else "RMGE01"
    with tempfile.TemporaryDirectory() as tmp:
        ra_log, cli_log = os.path.join(tmp, "ra"), os.path.join(tmp, "client")
        if name == "revision":
            remembered(tmp)
        try:
            procs.append(subprocess.Popen([sys.executable, "-u", os.path.join(HERE, "fake_ra.py"), str(web)],
                                          stdout=open(ra_log, "w"), stderr=subprocess.STDOUT, env={**os.environ, **server_env}))
            time.sleep(0.7)
            env = {**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": f"http://127.0.0.1:{web}"}
            procs.append(subprocess.Popen([CLIENT, "--no-ui", "--user", "tester", "--password", "x", "--port", str(ps2),
                                           "--wii-port", str(wii), "--game", f"{game}={HASH}"],
                                          stdout=open(cli_log, "w"), stderr=subprocess.STDOUT, env=env))
            time.sleep(1.5)
            subprocess.run([sys.executable, os.path.join(HERE, "fake_wii.py"), str(wii), str(frames), game],
                           stdout=subprocess.DEVNULL, env={**os.environ, **wii_env}, timeout=200)
            time.sleep(1)
        finally:
            for p in procs:
                p.send_signal(signal.SIGTERM)
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.kill()
        got = {int(n) for n in re.findall(r"^UNLOCK (\d+)$", open(ra_log).read(), re.M)}
        log = open(cli_log, errors="replace").read()
    refused = {int(n) for n in re.findall(r"cannot unlock here: (\d+)", log)}
    want = set(range(1, 23)) - {8}
    ok = want <= got and 8 not in got and refused == {8}
    if name == "own":
        ok = ok and "running in RMGE01 (the one USB Loader GX brings)" in log
    if name == "plain":
        ok = ok and "USB Loader GX brings" not in log
    if name == "revision":
        ok = ok and "is not at 8053A200" in log and "in SMNE01 at 8053A100" in log and "uses SMNE01" not in log
    print(f"{name}: {len(want & got)} of {len(want)} unlocked, refused {sorted(refused)}" +
          ("" if ok else f"; MISSING {sorted(want - got)}"))
    if not ok and "-v" in sys.argv:
        print(log)
    return ok


names = [a for a in sys.argv[1:] if a != "-v"] or [n for n in RUNS if n != "loss"]
sys.exit(0 if all([run(n) for n in names]) else 1)
