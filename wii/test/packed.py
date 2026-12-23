#!/usr/bin/env python3
"""[new file] [PS2] ZSO and CSO images in the games folder: the same game packed in every
way must get the hash and the serial its ISO gets. Then damaged files, which
must do no harm.

    packed.py [ZSO_TOOL.PY]     UDPFS Server's compressor, to pack one more"""
import importlib.util, os, re, shutil, signal, subprocess, sys, tempfile, time, zlib

import lz4.block

from disc_image import iso, pack
from ps2_env import OURS, HERE

tmp = tempfile.mkdtemp(); dvd = tmp + "/games/DVD"; os.makedirs(dvd)
bad = 0


def check(what, ok, more=""):
    global bad
    bad += not ok
    print("ok   " if ok else "WRONG", what, flush=True)
    if not ok: print(more[-2500:])              # noqa: E701


def deflate(level, strategy=zlib.Z_DEFAULT_STRATEGY):
    def go(b):
        c = zlib.compressobj(level, zlib.DEFLATED, -15, 9, strategy)
        return c.compress(b) + c.flush()
    return go


z4 = lambda b: lz4.block.compress(b, store_size=False)                                      # noqa: E731
z4hc = lambda b: lz4.block.compress(b, mode="high_compression", compression=12, store_size=False)   # noqa: E731
disc = iso("SLUS_203.12", 1)
ways = {
    "plain.iso": disc,
    "zso.zso": pack(disc, b"ZISO", z4hc), "zso fast, aligned.zso": pack(disc, b"ZISO", z4, align=3),
    "zso other name.ZSO": pack(disc, b"ZSO\0", z4), "zso 16 KB blocks.zso": pack(disc, b"ZISO", z4hc, block=16384),
    "zso nothing plain.zso": pack(disc, b"ZISO", z4, keep=True), "zso odd end.zso": pack(disc + b"abc", b"ZISO", z4),
    "cso.cso": pack(disc, b"CISO", deflate(9)), "cso fixed codes.cso": pack(disc, b"CISO", deflate(9, zlib.Z_FIXED), align=2),
    "cso stored.cso": pack(disc, b"CISO", deflate(0), keep=True), "cso Huffman only.cso": pack(disc, b"CISO", deflate(9, zlib.Z_HUFFMAN_ONLY)),
    "cso 32 KB blocks.cso": pack(disc, b"CISO", deflate(6), block=32768),
}
for name, data in ways.items():
    open(f"{dvd}/{name}", "wb").write(data)
if len(sys.argv) > 1:
    spec = importlib.util.spec_from_file_location("zso_tool", sys.argv[1]); tool = importlib.util.module_from_spec(spec); spec.loader.exec_module(tool)
    tool.compress_iso(dvd + "/plain.iso", dvd + "/from UDPFS Server.zso"); ways["from UDPFS Server.zso"] = None
open(dvd + "/other game.zso", "wb").write(pack(iso("SCES_503.60", 2), b"ZISO", z4))
open(dvd + "/version 2.zso", "wb").write((lambda b: b[:20] + b"\2" + b[21:])(ways["zso.zso"]))
open(dvd + "/cut short.zso", "wb").write(ways["zso.zso"][:len(ways["zso.zso"]) // 4])
open(dvd + "/empty.cso", "wb").close()
open(dvd + "/a text.zso", "w").write("not a disc " * 50)

env = {**os.environ, "XDG_CONFIG_HOME": tmp, "XERABORA_TEST_HOST": "http://127.0.0.1:9"}
os.makedirs(tmp + "/xerabora"); open(tmp + "/xerabora/gamedir", "w").write(tmp + "/games\n")
p = subprocess.Popen([OURS, "--no-ui", "--no-sound", "--user", "t", "--password", "x", "--port", "0", "--wii-port", "0", "--games", tmp + "/games"],
                     env=env, stdout=open(tmp + "/log", "w"), stderr=subprocess.STDOUT)
for _ in range(100):
    time.sleep(0.2)
    if re.search(r"games: \d+ images", open(tmp + "/log").read()):
        break
p.send_signal(signal.SIGTERM); p.wait(20)
log = open(tmp + "/log").read()
seen = {m[0]: (m[1], m[2]) for m in re.findall(r"games: DVD/(.*?), (\S+), hash (\S+)", log)}
want = seen.get("plain.iso")
check(f"an ISO: {want}", want is not None and want[0] == "SLUS_203.12" and len(want[1]) == 32, log)
wrong = {n: seen.get(n) for n in ways if seen.get(n) != want}
check(f"{len(ways) - 1} packed ones have the same serial and hash", not wrong, str(wrong) + log)
check("another game has another", seen.get("other game.zso", ("",))[0] == "SCES_503.60" and seen["other game.zso"][1] != want[1], log)
check("not taken: a version not known, one cut short, an empty file, a text",
      all(seen.get(n, ("", "none"))[1] == "none" for n in ("version 2.zso", "cut short.zso", "empty.cso", "a text.zso")), str(seen))

# And what counts.c needs of them, a serial and a hash, is what the scan leaves in its cache.
cache = open(tmp + "/xerabora/games.cache").read()
check("the scan is kept for the next start", cache.count(want[1]) == len(ways) and "from UDPFS" in cache or len(sys.argv) < 2, cache)

# Damaged files, with the compiler's checks on.
open(tmp + "/fuzz.c", "w").write('''
#include "image.c"
FILE *platform_fopen(const char *p, const char *m) { return fopen(p, m); }
void rc_hash_initialize_iterator(rc_hash_iterator_t *i, const char *p, const uint8_t *b, size_t n) { (void)i; (void)p; (void)b; (void)n; }
void rc_hash_destroy_iterator(rc_hash_iterator_t *i) { (void)i; }
int rc_hash_generate(char h[33], uint32_t c, const rc_hash_iterator_t *i) { (void)h; (void)c; (void)i; return 0; }
int main(int argc, char **argv)
{
    static unsigned char orig[1 << 20], b[1 << 20], out[70000];
    int i, n, r, taken = 0, whole = 0; unsigned x = 12345; FILE *f;
    for (i = 2; i < argc; i++) {
        f = fopen(argv[i], "rb"); n = (int)fread(orig, 1, sizeof(orig), f); fclose(f);
        for (r = 0; r < 1500; r++) {
            struct image *im; int k; unsigned long long at; size_t got = 0;
            memcpy(b, orig, (size_t)n);
            for (k = 0; k < 1 + r % 12; k++) { x = x * 1103515245u + 12345; b[(x >> 8) % (r % 3 ? (unsigned)n : 600u)] = (unsigned char)(x >> 3); }
            f = fopen(argv[1], "wb"); fwrite(b, 1, (size_t)(r % 5 ? n : n - (int)(x % (unsigned)n)), f); fclose(f);
            if (!(im = image_open(argv[1]))) continue;
            taken++;
            for (at = 16 * 2048; at < 16 * 2048 + 400000; at += 60000) got += image_read(im, at, out, 60000);
            image_read(im, ~0ULL - 5, out, 100); image_read(im, image_size(im) - 1, out, 100);
            whole += got > 300000;
            image_close(im);
        }
    }
    printf("%d opened, %d read to the end\\n", taken, whole);
    return 0;
}''')
rc = os.path.join(HERE, "..", "..", "third_party", "rcheevos", "include")
subprocess.run(["gcc", "-g", "-O1", "-Wall", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", os.path.join(HERE, "..", "..", "client", "src"), "-I", rc,
                tmp + "/fuzz.c", "-o", tmp + "/fuzz"], check=True)
r = subprocess.run([tmp + "/fuzz", tmp + "/x"] + [f"{dvd}/{n}" for n in ("zso.zso", "zso 16 KB blocks.zso", "cso.cso", "cso fixed codes.cso", "cso 32 KB blocks.cso")],
                   capture_output=True, text=True)
check(f"7500 damaged files: {r.stdout.strip()}, no read or write out of place", r.returncode == 0, r.stderr)
shutil.rmtree(tmp)
sys.exit(1 if bad else 0)
