"""[new file] A stand-in for the Wii side (stub, then agent), following the rules in
wii/stub/stub.c and wii/agent/agent.c, to check the PC side against
them. Like the real one it takes one packet a frame and its socket holds
only a few. Memory changes on a schedule so achievements can unlock.
    fake_wii.py PORT FRAMES GAMEID"""
import collections, os, random, re, socket, struct, sys, time

port = int(sys.argv[1]); frames = int(sys.argv[2]); gid = sys.argv[3].encode()
RXQ = 4                                        # packets the Wii's socket holds
HEAD, PART, NSLOT = 44, 1472 - 44, 8
mem1 = bytearray(0x01800000); mem2 = bytearray(0x04000000)
mem1[0:6] = gid
struct.pack_into(">I", mem1, 0x3124, 0x90010800)
struct.pack_into(">I", mem1, 0x006A1228, 0x80500000)          # a pointer
struct.pack_into(">I", mem1, 0x00500020, 0x90200000)          # a pointer into MEM2
struct.pack_into(">I", mem1, 0x00010700, 0x80610000)          # a pointer nothing remembers
mem1[0x10120] = 1
random.seed(7)
fn = b"".join(struct.pack(">I", random.getrandbits(32) & 0x7FFFFFFF | 0x7C000000) for _ in range(57))
where_fn = 0x004D33EC if gid.startswith(b"RMG") else 0x0053A100   # IOS_IoctlvAsync
mem1[where_fn:where_fn + len(fn)] = fn
SCHEDULE = {                                  # frame: (memory, offset, bytes)
    3100: (mem1, 0x10000, b"\x01"),
    3150: (mem2, 0x1000, b"\x12\x34"),
    3200: (mem1, 0x500010, b"\x00\x00\x00\x05"),
    3250: (mem2, 0x200004, b"\x03\x09"),     # 777
    3300: (mem1, 0x500030, b"\x80"),          # bit 7 of the byte the pointer + 0x30 names
    3350: (mem1, 0x500040, b"\x07"),          # through last frame's pointer
    3380: (mem1, 0x500050, b"\x09"),          # the old object
    3400: (mem1, 0x6A1228, b"\x80\x60\x00\x00"),  # the pointer moves to a new one
    3420: (mem1, 0x10100, b"\x02"),          # index 2 ...
    3440: (mem1, 0x600028, b"\x2a"),          # ... entry 2 of the table at the pointer (+8): 42
    3460: (mem1, 0x600080, b"\x05"),
    3480: (mem1, 0x600090, b"\x03"),          # through the remembered pointer
    3490: (mem1, 0x10400, b"\x03\x05"),       # 3 * 5
    3495: (mem1, 0x10500, b"\x14"),           # 20 / 4
    3500: (mem1, 0x600104, b"\x07"),
    3510: (mem1, 0x60020F, b"\x09"),
    3560: (mem1, 0x500060, b"\x05"),          # through what the pointer was before it moved
    3565: (mem1, 0x600024, b"\x80\x62\x00\x00"),   # a pointer in the object: 0, then here,
    3570: (mem1, 0x600024, b"\x80\x63\x00\x00"),   # then there: its prior is the first
    3585: (mem1, 0x10110, b"\x02"),
    3590: (mem1, 0x600532, b"\x03"),          # (2 + 1) * 16 + 0x600502
    3580: (mem1, 0x620004, b"\x09"),
    3530: (mem1, 0x10600, b"\x04"),
    3535: (mem1, 0x6100A0, b"\x06"),          # through the pointer at 0x10700
    3540: (mem1, 0x6000A8, b"\x07"),
    3545: (mem1, 0x600074, b"\x05"),
    3550: (mem1, 0x6000B0, b"\x08"),
    3520: (mem1, 0x600305, b"\x06"),          # (~bit0 of 0x10200 = 1) * 16 + 0x600070
}


def where(a, n):
    if a + n <= 0x01800000:
        return mem1, a
    if 0x10000000 <= a and a + n <= 0x13600000:
        return mem2, a - 0x10000000
    return None


DATA = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "client", "src", "wii_data.c")).read()
PREV_AT = int(re.search(r"wii_agent_prev = (0x[0-9a-f]+)", DATA).group(1), 16)


def read(a, n):
    if PREV_AT <= a < PREV_AT + 512:           # the agent's own memory: its delta_prev
        k = (a - PREV_AT) // 4
        return struct.pack(">I", dprev[k] if k < len(dprev) else 0)[:n]
    w = where(a, n)
    return bytes(w[0][w[1]:w[1] + n]) if w else bytes(n)


s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setblocking(False)
pc = ("127.0.0.1", port)
rxq = collections.deque()
agent = bytearray(); have = 0; loaded = False; lst = None; list_id = 0; seq = 0; ioctlv = 0; dump = None; scan = 0; ref = b''
got_id = 0; got = bytearray(); bad = 0; last_beat = -100; dropped_rx = 0
prev_blocks = []; need_key = True; last_key = -100; sent_key = sent_delta = 0


def own_agent():
    """The agent as the client carries it (client/src/wii_data.c): what the loader puts in memory."""
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "client", "src", "wii_data.c")).read()
    body = src.split("wii_agent[", 1)[1].split("{", 1)[1].split("}", 1)[0]
    return bytes(int(x, 0) for x in body.replace("\n", " ").split(",") if x.strip())


OWN = own_agent() if os.environ.get("OWN") else b""
LOSS = float(__import__('os').environ.get('LOSS', '0'))
for frame in range(1, frames):
    time.sleep(1 / 240)
    struct.pack_into(">I", mem1, 0x20000, frame)
    if frame in SCHEDULE:
        m, o, b = SCHEDULE[frame]; m[o:o + len(b)] = b
    while True:                                # the socket: a few packets, the rest lost
        try:
            d, _ = s.recvfrom(4096)
        except BlockingIOError:
            break
        if len(rxq) < RXQ: rxq.append(d)
        else: dropped_rx += 1
    if not loaded:
        s.sendto(struct.pack(">I I 8s 6Ii", 0x57424831, 4, gid + b"\0\0", frame, 0xC0A80410, have, 0x90001800, 0, 0, 0), pc)
        if not rxq: continue
        d = rxq.popleft()
        m, total, off, ln, ssum, entry = struct.unpack(">6I", d[:24])
        if OWN and total == len(OWN) and ssum == sum(struct.unpack(f">{total//4}I", OWN)) & 0xFFFFFFFF:
            print("fake: runs the loader's own agent", flush=True); loaded = True; continue
        if off == have:
            agent[off:off + ln] = d[24:24 + ln]; have += ln
        if have == total:
            assert sum(struct.unpack(f">{total//4}I", agent)) & 0xFFFFFFFF == ssum
            print(f"fake: agent loaded, {total} bytes, entry +{entry:#x}", flush=True)
            loaded = True
        continue
    if rxq:                                    # one packet a frame
        d = rxq.popleft(); m = d[:4]
        if m == b"WBF1":
            if not ioctlv: print(f"fake: told ioctlv {struct.unpack('>I', d[4:8])[0]:#x}", flush=True)
            ioctlv = struct.unpack(">I", d[4:8])[0]
        elif m == b"WBI1" and not scan:           # look for it here: 4 seconds, then say so
            lo, hi, nw = struct.unpack(">3I", d[4:16]); scan = frame + 240; ref = d[16:16 + 4 * nw]
            print(f"fake: looking for {nw} words", flush=True)
        elif m == b"WBM1": dump = struct.unpack(">II", d[4:12])
        elif m == b"WBL1":
            _, lid, total, off, ln = struct.unpack(">5I", d[:20])
            if lid != got_id: got_id, got = lid, bytearray()
            if off == len(got):
                got += d[20:20 + ln]
                if len(got) >= total:
                    magic, e, nbytes, n = struct.unpack(">4I", got[:16])
                    ok = magic == 0x52415743 and 16 + 4 * e + 4 <= len(got)   # "RAWC", wii/agent/agent.c
                    ents = struct.unpack(f">{e}I", got[16:16 + 4 * e]) if ok else ()
                    dat = 16 + 4 * e
                    nd = struct.unpack(">I", got[dat:dat + 4])[0] if ok else 0
                    drefs = struct.unpack(f">{nd}I", got[dat + 4:dat + 4 + 4 * nd]) if nd else ()
                    at = dat + 4 + 4 * nd; nodes = []
                    for i in range(n if ok else 0):
                        w, o = struct.unpack(">2I", got[at:at + 8]); sc = 1
                        if (w >> 26) & 1: sc = struct.unpack(">I", got[at + 8:at + 12])[0]
                        at += 12 if (w >> 26) & 1 else 8
                        nodes.append((w & ~(1 << 26), o, sc))
                    ok = ok and at <= len(got) and at + 4 * n + 2 * e <= 38048
                    size = sum(w >> 29 for w in ents) + sum((w >> 13) & 7 for w, _, _ in nodes if not (w >> 28) & 3)
                    ok = ok and sum(w >> 29 for w in ents) == nbytes and size <= NSLOT * PART and e <= 8192 and n <= 4096
                    if ok: rawlist = bytes(got)
                    if ok: lst, list_id, need_key, dprev = (ents, nodes, drefs), lid, True, [0] * len(drefs); print(f"fake: list {lid:#x}: {e} entries, {n} nodes, {size} bytes a frame ({dropped_rx} packets lost so far)", flush=True)
                    else: bad = lid; print("fake: list refused", flush=True)
                    got_id, got = 0, bytearray()
    DROP = int(__import__('os').environ.get('DROP', '0'))   # the frame the socket stops working (a reconnect test)
    if DROP and frame == DROP:
        print("fake: the socket stops working", flush=True)
    if DROP and DROP <= frame < DROP + 400:     # silent: sends stall, then 5 s, then reconnect
        if frame == DROP + 399:
            s.close(); s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setblocking(False)
            s.sendto(struct.pack(">17I", 0x57424231, 4, frame, list_id, got_id, len(got), bad, 0, 0, 0, ioctlv,
                                 1, 1, 0, 0, 1, 309), pc)
            need_key = True
            print("fake: reconnected on a new socket", flush=True)
        continue
    if dump:
        a, n = dump; dump = None; n = min(n, 1460)
        data = mem1[a - 0x80000000:a - 0x80000000 + n] if 0x80000000 <= a and a + n <= 0x81800000 else bytes(n)
        s.sendto(struct.pack(">3I", 0x57424E31, a, n) + data, pc); continue
    if scan and frame == scan and not ioctlv:
        at = mem1.find(ref)                    # the stand-in's function has nothing to mask
        ioctlv = 0x80000000 + at if at >= 0 else 0; last_beat = -100
    if not list_id:
        if frame - last_beat >= (2 if got_id else 30):
            last_beat = frame
            s.sendto(struct.pack(">20I", 0x57424231, 4, frame, 0, got_id, len(got), bad, 0, 0, 0, ioctlv, 0, 0, 0, 0, 0, 0,
                                 0 if not scan else 2 if frame >= scan else 1, 57 if ioctlv else 9, ioctlv), pc)
        continue
    ents, nodes, drefs = lst; out = bytearray(); offs = []; nval = []
    dprev_before = list(dprev)
    for w in ents:
        offs.append(len(out)); out += read(w & 0x1FFFFFFF, w >> 29)
    def now(r):
        k = r & 0x3FFFFFFF
        return nval[k] if r & 0x80000000 else int.from_bytes(out[offs[k]:offs[k] + (ents[k] >> 29)], "big")
    def before(p):                             # the value the frame before, or (bit 30) before it last changed
        return dprev[p + 1] if drefs[p] & 0x40000000 and now(drefs[p]) != dprev[p + 1] else dprev[p]
    def term(w, scale):
        p, fromn, sh, wd = w & 0xFFF, (w >> 12) & 1, (w >> 16) & 31, (w >> 21) & 63
        if (w & 0x70000000) == 0x60000000: return 0   # a constant second term
        if (w >> 27) & 1: pv = before(p)
        else: pv = nval[p] if fromn else int.from_bytes(out[offs[p]:offs[p] + (ents[p] >> 29)], "big")
        pv >>= sh
        if wd and wd < 32: pv &= (1 << wd) - 1
        return pv * scale
    for i, (w, offset, scale) in enumerate(nodes):
        sz = (w >> 13) & 7
        if (w & 0x30000000) == 0x20000000:     # an operation's second term: worked out with it
            nval.append(0); continue
        a = (term(w, scale) + offset) & 0xFFFFFFFF
        if (w >> 28) & 1:                      # an operation: no read, no bytes
            w2, o2, s2 = nodes[i + 1]
            b = (o2 + (0 if (w2 >> 30) & 1 else term(w2, s2))) & 0xFFFFFFFF
            op = w >> 29
            r = [a + b, a * b, a // b if b else 0, a % b if b else 0, a & b, a ^ b][op]
            nval.append(r & 0xFFFFFFFF); continue
        raw = read(a, sz) if where(a, sz) else bytes(sz)
        out += raw
        nval.append(int.from_bytes(raw, "big"))
    if os.environ.get("DUMP") and frame == int(os.environ["DUMP"]):   # for tests/agent_host.c
        d = os.environ.get("DUMPDIR", "/tmp")
        open(d + "/list.bin", "wb").write(rawlist); open(d + "/mem1.bin", "wb").write(mem1)
        open(d + "/mem2.bin", "wb").write(mem2); open(d + "/snap.bin", "wb").write(bytes(out))
        open(d + "/dprev.bin", "wb").write(struct.pack(f">{len(dprev_before)}I", *dprev_before))
    dprev = [before(i) if r & 0x40000000 else now(r) for i, r in enumerate(drefs)]
    seq += 1
    out = bytes(out)
    nblk = (len(out) + 27) // 28
    blocks = [out[i * 28:(i + 1) * 28] for i in range(nblk)]
    changed = [i for i in range(nblk) if i >= len(prev_blocks) or blocks[i] != prev_blocks[i]]
    body = b"".join(struct.pack(">H", i) + blocks[i] for i in changed)
    prev_blocks = blocks
    if not need_key and frame - last_key < 30 and len(body) <= PART:
        pkt = struct.pack(">11I", 0x57424431, seq, frame, list_id, len(out), 0, ioctlv, len(changed), seq - 1, got_id, len(got)) + body
        if random.random() >= LOSS: s.sendto(pkt, pc)
        sent_delta += 1
        continue
    need_key = False; last_key = frame; sent_key += 1
    parts = [(off, out[off:off + PART]) for off in range(0, len(out), PART)]
    random.shuffle(parts)                      # any order
    for off, part in parts:
        if random.random() < LOSS: continue
        s.sendto(struct.pack(">11I", 0x57425331, seq, frame, list_id, len(out), 0, ioctlv, off, len(part), got_id, len(got)) + part, pc)
print(f"fake: {sent_key} whole snapshots, {sent_delta} changes only", flush=True)
print("fake: done", flush=True)
