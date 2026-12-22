/* [new file] wiira agent: sent by the PC, run by the stub once a frame, from
   REGION + R_AGENT (linked there). Nothing in it belongs to one game.

   It starts with its own IOS requests through the IPC mailbox (ipc.h),
   like the stub. Those confuse the bookkeeping of some games' IPC code
   when they come every frame (Donkey Kong Country Returns froze loading
   a save), so the PC finds the game's own IOS_IoctlvAsync (it can read
   the game's code with WBM1) and tells the agent (WBF1); from then on
   the agent's requests go through the game, with callbacks.

   It takes a watch list from the PC (WBL1) and, every frame, sends the
   values the list names (WBS1). The list and the snapshot are xeRAbora's
   (protocol/ra_watch.h), big-endian, so the PC side is xeRAbora's
   client with the Wii as one more console:

     u32 'RAWC', entries, bytes (their values), nodes
     u32 entry[entries]   size << 29 | address (29 bits)
     u32 deltas, ref[deltas]   (see below)
     node[nodes]          u32 w, offset, then scale only when w has
                          bit 26 set (most are 1): 8 or 12 bytes

   The list is xeRAbora's (RAWL) made smaller: with nodes of 8 bytes and
   their values kept after the list, not in a fixed table, the 64 KB
   region holds about 3,000 chains where RAWL held 2,048.

   A node follows a pointer: the parent's value (an entry, or an earlier
   node when from_node is set) read big-endian, (value >> shift), keep
   width bits (0: all), times scale, plus offset: read size bytes there.
   With bit 27 set the parent is a slot in the delta table before the
   nodes (u32 count, u32 refs: bit 31 a node, else an entry), and
   the value used is that entry's or node's from the frame before. A
   ref with bit 30 set keeps instead what the value was before it last
   changed (rcheevos' prior); the slot after it holds the same entry's or
   node's value from the frame before, which tells when it does.
   With bit 28 set a node is an operation, not a read: A op B, 32 bits,
   where A is its term (parent, shift, width, times scale) plus its
   offset, and B the next node's (bit 29) term plus offset, or that
   node's offset alone when it has bit 30 set. The operation is bits
   29-31: + * / % & ^ (dividing by 0 gives 0, as in rcheevos). It adds
   nothing to the snapshot. An address worked out from two memory
   values (a table's base plus an index times a stride), or one value
   divided, masked or xored, hangs off such a node.

   The snapshot: each entry's bytes, as they are in memory, then each
   node's bytes (size of them; zeros where a pointer leads nowhere). The
   PC follows the same pointers from these values to know each node's
   address, so the snapshot does not carry them.

   Most frames only a little of it changes, so most frames send "WBD1":
   the 28-byte blocks that changed since the frame before, in one small
   packet. Every half second, or when more changed than one packet
   holds, or after a send failed, the whole snapshot goes ("WBS1"). The
   Wii's network and its disc and USB reads share one processor: four
   packets a frame made streamed cutscene audio stutter.

   A snapshot bigger than one packet goes in several. With the game's
   IOS_IoctlvAsync they go one after another, each sent from the last
   one's callback, so the agent never has more than one send and one
   receive in the game's IPC queue (16 requests, shared with the game's
   own: more than that and its save-file requests fail). On the agent's
   own requests, a part a frame.

   Addresses are RetroAchievements' Wii addresses: 0x00000000-0x017FFFFF
   is MEM1 (0x80000000), 0x10000000-0x13FFFFFF is MEM2 (0x90000000).
   Anything else reads as zero. */

#ifndef AGENT_TEST
#define AGENT_TEST 0
#endif

#include "../wiira.h"
#include "../ipc.h"

#define MAX_NODES   4096                    /* a parent index has 12 bits */
#define HEAD        44                      /* a WBS1 packet's header */
#define PART_MAX    (TX_MAX - HEAD)         /* snapshot bytes in one packet */
#define NSLOT       8                       /* packets a snapshot can take */
#define SNAP_MAX    (NSLOT * PART_MAX)
#define R_SLOTS     (REGION_SIZE - NSLOT * TX_MAX)   /* the packets, built in place */
#define MAX_ENTRIES 8192                    /* a parent can only be one of the first 4096 */
#define BLK         28                      /* a block of the snapshot; PART_MAX holds 51 */
#define BLK_PER_PART (PART_MAX / BLK)
#define MAX_BLK     (NSLOT * BLK_PER_PART)
#define KEY_EVERY   30                      /* frames between whole snapshots */
#define LIST_MAX    (R_SLOTS - R_AGENT_DATA - sizeof(struct agent_vars))
#define M_RAWC      0x52415743

#define N_PARENT(w)    ((w) & 0x0FFF)
#define N_FROM_NODE(w) (((w) >> 12) & 1)
#define N_SIZE(w)      (((w) >> 13) & 7)
#define N_SHIFT(w)     (((w) >> 16) & 31)
#define N_WIDTH(w)     (((w) >> 21) & 31)
#define N_SCALED(w)    (((w) >> 26) & 1)    /* a scale word follows the offset */
#define N_DELTA(w)     (((w) >> 27) & 1)
#define N_SUM(w)       (((w) >> 28) & 1)    /* an operation on two terms, not a read */
#define N_OP(w)        ((w) >> 29)          /* on it: 0 + 1 * 2 / 3 % 4 & 5 ^ */
#define N_TERM2(w)     (((w) & 0x30000000) == 0x20000000)   /* its second term */
#define N_CONST(w)     (((w) >> 30) & 1)    /* the second term is its offset alone */
#define MAX_DELTA      128
#define REF_NODE       0x80000000
#define REF_PRIOR      0x40000000
#define REF_INDEX(r)   ((r) & 0x3FFFFFFF)

typedef s32 (*ios_cb)(s32 result, void *arg);
typedef s32 (*ioctlv_fn)(s32 fd, s32 cmd, u32 nin, u32 nio, iovec *vec, ios_cb cb, void *arg);

struct agent_vars {
    struct ios_req send_req, recv_req;   /* 32-byte aligned: first */
    u8 send_params[NSLOT][64];
    iovec send_vec[NSLOT][4];
    u32 recv_params[8];
    iovec recv_vec[4];
    u32 ready;
    u32 frame;
    u32 tx_pend;          /* sends in flight, a bit each */
    volatile u32 tx_done; /* set by the callbacks */
    u32 tx_own;           /* the send in flight is our own request */
    volatile u32 chain_k; /* the next part the callback sends */
    u32 chain_n;          /* parts in this snapshot */
    s32 top_fd;
    u32 rx_busy;
    u32 list_id;          /* the list in use (0: none) */
    u32 got_id;           /* the list being received */
    u32 got;              /* its bytes so far */
    u32 nodes, entries;
    u32 seq, sent, dropped, errors, bad_list, values, last_beat;
    u32 ioctlv;           /* the game's IOS_IoctlvAsync, once the PC found it */
    u32 rx_game;          /* the receive went through the game */
    s32 rx_result;        /* written by the callback */
    u32 rx_cb;            /* set by the callback */
    u32 dump_addr, dump_len;    /* a WBM1 to answer */
    u32 tx_at;            /* the frame the sends in flight went out */
    volatile u32 good_at; /* the last frame a send got through */
    u32 stalls;           /* sends that never came back */
    u32 reconnects;
    u32 rc_phase;         /* reconnecting: the step (0: not) */
    u32 *node_val;                /* each node's value this frame: after the list */
    const u32 *node0;             /* the first node, in the list */
    u32 snap_off;                 /* the part of the snapshot to send next (0: take one) */
    u32 scan;                     /* looking for IOS_IoctlvAsync: 0 no, 1 yes, 2 done */
    u32 scan_at;                  /* below this is still to search */
    u32 scan_best, scan_where;    /* the closest so far: words alike, and where */
    struct wb_stub *st;           /* for the crash report */
    u16 *offs;                    /* each entry's value in the snapshot: after node_val */
    u32 bhash[MAX_BLK + 7];       /* each block's hash as last sent */
    u32 last_key;                 /* the frame the last whole snapshot went */
    u32 deltas;                   /* values kept from the frame before */
    const u32 *delta_ref;         /* in the list */
    u32 delta_prev[MAX_DELTA];
    u32 need_key;                 /* the PC may have lost track: send a whole one */
    u32 rc_out, rc_wait, rc_tries; /* reconnecting: a request out, when to go on, polls */
    s32 rc_err;                   /* the last failure: its result */
    u32 rc_fail, rc_why, rc_from, report;   /* its step; why it began; when; tell the PC */
    u32 crash_back;               /* where the game's own crash handler goes on */
    u32 crash_back2;              /* the watching agent: the game's video interrupt handler */
    u32 quiet, reports;           /* retraces since the last picture; reports sent */
};

#define V ((struct agent_vars *)(REGION + R_AGENT_DATA))

/* Called by the game's IPC interrupt handler: the usual calling
   convention, and absolute addresses are fine (the agent is linked where
   it runs). */
static s32 on_send(s32 result, void *arg)
{
    struct agent_vars *v = V;

    (void)arg;
    if (result < 0) {
        v->errors++;
        v->need_key = 1;         /* the PC may have missed a part */
    } else
        v->good_at = v->frame;
    if (result >= 0 && v->chain_k < v->chain_n) {   /* the next part, at once */
        u32 k = v->chain_k++;
        if (((ioctlv_fn)v->ioctlv)(v->top_fd, SO_SENDTO, 2, 0, v->send_vec[k], on_send, 0) == 0) {
            v->sent++;
            return 0;
        }
        v->errors++;
        v->need_key = 1;
    }
    v->chain_n = 0;
    v->tx_done |= 1;
    return 0;
}

static s32 on_recv(s32 result, void *arg)
{
    (void)arg;
    V->rx_result = result;
    V->rx_cb = 1;
    return 0;
}

struct ctx {
    struct wb_stub *st;
    struct agent_vars *v;
    u8 *list;
    u8 *rx, *tx;
    u8 *slots;            /* NSLOT packets of TX_MAX */
};

static __attribute__((noinline)) void light(u32 on)
{
    if (on) *(volatile u32 *)GPIO_OUT |= SLOT_LED;
    else *(volatile u32 *)GPIO_OUT &= ~SLOT_LED;
}

/* The end of the MEM2 a game can read. The game maps MEM2 with BATs up
   to the start of IOS's memory, 0x93800000 at the most on a retail Wii
   (OSMemory.c, BATConfig: 52, 56 or 64 MB by where IOS starts); a read
   above that is an exception that stops the game. 0x93600000 is where
   IOS's memory starts in the games tried. */
#define MEM2_END 0x13600000u

/* A RetroAchievements address to where it is, or 0. */
static const u8 *where(u32 addr, u32 size)
{
    if (addr + size <= 0x01800000 && addr + size >= addr)
        return (const u8 *)(0x80000000 + addr);
    if (addr >= 0x10000000 && addr + size <= MEM2_END && addr + size >= addr)
        return (const u8 *)(0x90000000 + (addr - 0x10000000));
    return 0;
}

/* size bytes at p as a big-endian number. */
static u32 be_value(const u8 *p, u32 size)
{
    u32 v = 0, i;
    for (i = 0; i < size; i++) v = (v << 8) | p[i];
    return v;
}

static u32 entry_size(u32 e) { return e >> 29; }

/* Sets up packet k (0..NSLOT-1) of len bytes at buf: its address and
   vectors. */
static __attribute__((noinline)) void prepare(struct ctx *c, u32 k, u8 *buf, u32 len)
{
    const struct wb_cfg *cf = (const struct wb_cfg *)c->st->cfg;
    struct agent_vars *v = c->v;
    u32 *p = (u32 *)v->send_params[k], i;
    iovec *vec = v->send_vec[k];

    for (i = 0; i < 16; i++) p[i] = 0;
    p[0] = (u32)c->st->sock;
    p[2] = 1;                    /* has a destination */
    p[3] = (8u << 24) | (AF_INET << 16) | (cf->pc_port & 0xFFFF);
    p[4] = cf->pc_ip;
    vec[0].base = buf;
    vec[0].len = len;
    vec[1].base = p;
    vec[1].len = 40;
    dc_flush(buf, len);
}

/* Sends prepared packet 0; with the game's IOS_IoctlvAsync, packets 1
   to chain_n - 1 follow from the callback. 1 when on its way. */
static u32 send_prepared(struct ctx *c)
{
    struct agent_vars *v = c->v;
    s32 rc;

    v->top_fd = c->st->top;
    if (v->ioctlv) {
        v->chain_k = 1;
        rc = ((ioctlv_fn)v->ioctlv)(c->st->top, SO_SENDTO, 2, 0, v->send_vec[0], on_send, 0);
        if (rc != 0) rc = -1;
    } else {
        rc = ipc_ioctlv(&v->send_req, c->st->top, SO_SENDTO, 2, 0, v->send_vec[0]);
        if (rc == 0)
            v->tx_own = 1;
    }
    if (rc == 0) {
        v->tx_pend = 1;
        v->tx_at = v->frame;
        v->sent++;
        return 1;
    }
    v->chain_n = 0;
    if (rc == 1)
        v->dropped++;            /* the mailbox was busy */
    else
        v->errors++;
    return 0;
}

static u32 send_now(struct ctx *c, u8 *buf, u32 len)
{
    c->v->chain_n = 0;
    prepare(c, 0, buf, len);
    return send_prepared(c);
}

static void post_recv(struct ctx *c)
{
    struct agent_vars *v = c->v;
    s32 rc;

    v->recv_params[0] = (u32)c->st->sock;
    v->recv_params[1] = 0;
    v->recv_vec[0].base = v->recv_params;
    v->recv_vec[0].len = 8;
    v->recv_vec[1].base = c->rx;
    v->recv_vec[1].len = RX_MAX;
    v->recv_vec[2].base = 0;
    v->recv_vec[2].len = 0;
    v->rx_game = v->ioctlv != 0;
    v->rx_cb = 0;
    if (v->rx_game) {
        rc = ((ioctlv_fn)v->ioctlv)(c->st->top, SO_RECVFROM, 1, 2, v->recv_vec, on_recv, 0);
        if (rc != 0) rc = -1;
    } else
        rc = ipc_ioctlv(&v->recv_req, c->st->top, SO_RECVFROM, 1, 2, v->recv_vec);
    if (rc == 0)
        v->rx_busy = 1;
    else if (rc < 0)
        v->errors++;
}

/* Checks a complete list and how many bytes a frame of it takes. */
static u32 check_list(struct ctx *c)
{
    struct agent_vars *v = c->v;
    const u32 *h = (const u32 *)c->list;
    const u32 *en = h + 4, *end = (const u32 *)(c->list + (v->got & ~3u)), *p, *dt;
    u32 e = h[1], n = h[3], i, d, bytes = 0, prev = 0;

    if (v->got < 16 || h[0] != M_RAWC || e == 0 || e > MAX_ENTRIES || n > MAX_NODES || 16 + e * 4 + 4 > v->got)
        return 0;
    /* after the list: the nodes' values, then where the entries' are */
    v->node_val = (u32 *)end + (v->got & 3 ? 1 : 0);
    v->offs = (u16 *)(v->node_val + n);
    if ((u8 *)(v->offs + e) > c->list + LIST_MAX)
        return 0;
    for (i = 0; i < e; i++) {
        u32 sz = entry_size(en[i]);
        if (sz == 0 || sz > 4)
            return 0;
        v->offs[i] = (u16)bytes;
        bytes += sz;
        if (bytes > SNAP_MAX)
            return 0;
    }
    if (bytes != h[2])
        return 0;
    dt = en + e;
    d = dt[0];
    if (d > MAX_DELTA || dt + 1 + d > end)
        return 0;
    for (i = 0; i < d; i++) {
        u32 r = dt[1 + i];
        if (REF_INDEX(r) >= ((r & REF_NODE) ? n : e))
            return 0;
        v->delta_prev[i] = 0;
    }
    v->deltas = d;
    v->delta_ref = dt + 1;
    p = v->node0 = dt + 1 + d;
    for (i = 0; i < n; i++) {
        u32 w, sz;
        if (p + 2 > end)
            return 0;
        w = p[0];
        sz = N_SIZE(w);
        p += 2 + N_SCALED(w);
        if (p > end)
            return 0;
        if (N_TERM2(w) && (i == 0 || !N_SUM(prev)))
            return 0;
        if (N_SUM(prev) && !N_TERM2(w))
            return 0;            /* a sum's second term follows it */
        prev = w;
        if (N_TERM2(w) && N_CONST(w))
            continue;            /* a constant: no parent, no size */
        if (sz == 0 || sz > 4)
            return 0;
        if (N_DELTA(w) ? N_PARENT(w) >= v->deltas : N_PARENT(w) >= (N_FROM_NODE(w) ? i : e))
            return 0;
        if (N_SUM(w) && N_OP(w) > 5)
            return 0;
        if (!N_SUM(w) && !N_TERM2(w))
            bytes += sz;
    }
    if (N_SUM(prev) || bytes > SNAP_MAX)
        return 0;
    v->nodes = n;
    v->entries = e;
    return bytes;
}

/* "WBL1": list id, total, offset, length, 0, then the bytes. */
/* The game's IOS_IoctlvAsync, found here. The PC used to read the game's
   whole code over the network for this, some 6,000 packets each way
   through the IPC mailbox while the game was loading from it. Now it
   sends the function's instructions, without what linking decides, and
   the agent looks for them a piece a frame, the highest first (the SDK is
   linked last): about four seconds for 8 MB. */
#define SCAN_WORDS 64
#define SCAN_STEP  0x8000

static u32 insn_mask(u32 w)
{
    u32 op = w >> 26;

    if (op == 18)
        return w & 0xFC000003;
    if (op == 16)
        return w & 0xFFFF0003;
    if ((op >= 7 && op <= 8) || (op >= 10 && op <= 15) || (op >= 24 && op <= 29) || (op >= 32 && op <= 55))
        return w & 0xFFFF0000;
    return w;
}

static void scan_step(struct ctx *c)
{
    struct agent_vars *v = c->v;
    const u32 *in = (const u32 *)c->list, *ref = in + 4;
    u32 n = in[3], lo = in[1], k, hits;
    const u32 *p = (const u32 *)v->scan_at, *end;

    end = (const u32 *)(v->scan_at - lo > SCAN_STEP ? v->scan_at - SCAN_STEP : lo);
    while (p > end) {
        p--;
        /* two of the first four alike, then nine in ten of them all */
        for (hits = 0, k = 0; k < n && (k != 4 || hits >= 2); k++) hits += insn_mask(p[k]) == ref[k];
        if (k < n)
            continue;
        if (hits > v->scan_best) {
            v->scan_best = hits;
            v->scan_where = (u32)p;
        }
        if (hits * 10 >= n * 9) {
            v->ioctlv = (u32)p;
            v->scan = 2;
            return;
        }
    }
    v->scan_at = (u32)end;
    if (v->scan_at <= lo)
        v->scan = 2;
}

static void got_packet(struct ctx *c, u32 n)
{
    struct agent_vars *v = c->v;
    const u32 *in = (const u32 *)c->rx;
    u32 id, total, off, len, i;

    dc_invalidate(c->rx, n);
    if (n >= 8 && in[0] == M_WBF1) {          /* the game's IOS_IoctlvAsync */
        if (in[1] >= 0x80004000 && in[1] < 0x81800000 && !(in[1] & 3))
            v->ioctlv = in[1];
        return;
    }
    if (n >= 16 && in[0] == M_WBI1) {         /* find it here */
        if (v->scan == 1 || v->ioctlv || v->list_id)
            return;
        for (i = 0; i < 4 + SCAN_WORDS; i++) ((u32 *)c->list)[i] = in[i];   /* no list yet: its room is free */
        v->got_id = v->got = 0;
        v->scan_best = v->scan_where = 0;
        v->scan_at = in[2] & ~3u;
        v->scan = 1;
        return;
    }
    if (n >= 12 && in[0] == M_WBM1) {         /* read memory */
        v->dump_addr = in[1];
        v->dump_len = in[2] > TX_MAX - 12 ? TX_MAX - 12 : in[2];
        return;
    }
    if (n < 20 || in[0] != M_WBL1)
        return;
    id = in[1];
    total = in[2];
    off = in[3];
    len = in[4];
    if (id == 0 || total > LIST_MAX || len > n - 20 || off + len > total)
        return;
    if (id != v->got_id) {
        v->got_id = id;
        v->got = 0;
        v->list_id = 0;          /* the old list's node values sit where this one goes */
    }
    if (off != v->got)
        return;
    for (i = 0; i < len; i++) c->list[off + i] = c->rx[20 + i];
    v->got += len;
    if (v->got < total)
        return;
    v->list_id = 0;
    v->snap_off = 0;
    v->need_key = 1;
    v->values = check_list(c);
    if (v->values)
        v->list_id = id;
    else
        v->bad_list = id;
    v->got_id = 0;
    v->got = 0;
}

/* Byte i of the snapshot, in the packet it goes out in. */
static u8 *snap_at(struct ctx *c, u32 i)
{
    return c->slots + (i / PART_MAX) * TX_MAX + HEAD + i % PART_MAX;
}

/* An entry's or a node's value this frame, by its delta table ref. */
static __attribute__((noinline)) u32 now(struct ctx *c, u32 r)
{
    struct agent_vars *v = c->v;
    u32 p = REF_INDEX(r), pv = 0, j;

    if (r & REF_NODE)
        return v->node_val[p];
    for (j = 0; j < entry_size(((const u32 *)c->list + 4)[p]); j++)
        pv = (pv << 8) | *snap_at(c, v->offs[p] + j);
    return pv;
}

/* What slot p of the delta table stands for this frame. */
static __attribute__((noinline)) u32 before(struct ctx *c, u32 p)
{
    const u32 *k = &c->v->delta_prev[p];
    u32 r = c->v->delta_ref[p];

    return (r & REF_PRIOR) && now(c, r) != k[1] ? k[1] : k[0];
}

/* A node word's parent value: (value >> shift), width bits, times scale. */
static u32 term(struct ctx *c, u32 w, u32 scale)
{
    u32 width = N_WIDTH(w), pv;

    pv = N_DELTA(w) ? before(c, N_PARENT(w)) : now(c, N_PARENT(w) | (N_FROM_NODE(w) << 31));
    pv >>= N_SHIFT(w);
    if (width != 0)
        pv &= (1u << width) - 1;
    return pv * scale;
}

/* Writes a snapshot into the packets: the entries' bytes, then the
   nodes'. */
static void take(struct ctx *c)
{
    struct agent_vars *v = c->v;
    const u32 *en = (const u32 *)c->list + 4;
    const u32 *nd = v->node0;
    u8 *o = c->slots + HEAD, *end = c->slots + TX_MAX;
    u32 i, j;

#define PUT(b) do { if (o == end) { end += TX_MAX; o = end - PART_MAX; } *o++ = (b); } while (0)
#define NEXT(p) ((p) + 2 + N_SCALED((p)[0]))
#define SCALE(p) (N_SCALED((p)[0]) ? (p)[2] : 1)
    for (i = 0; i < v->entries; i++) {
        u32 sz = entry_size(en[i]);
        const u8 *src = where(en[i] & 0x1FFFFFFF, sz);
        for (j = 0; j < sz; j++) PUT(src ? src[j] : 0);
    }
    for (i = 0; i < v->nodes; i++, nd = NEXT(nd)) {
        u32 w = nd[0], sz = N_SIZE(w), a;
        const u8 *src;

        a = term(c, w, SCALE(nd)) + nd[1];
        if (N_SUM(w)) {
            const u32 *n2 = NEXT(nd);
            u32 w2 = n2[0], b = n2[1], r;
            if (!N_CONST(w2))
                b += term(c, w2, SCALE(n2));
            switch (N_OP(w)) {
                case 0: r = a + b; break;
                case 1: r = a * b; break;
                case 2: r = b ? a / b : 0; break;
                case 3: r = b ? a % b : 0; break;
                case 4: r = a & b; break;
                default: r = a ^ b; break;
            }
            v->node_val[i] = r;
            v->node_val[i + 1] = 0;
            i++;                 /* its second term */
            nd = n2;
            continue;
        }
        src = where(a, sz);
        for (j = 0; j < sz; j++) PUT(src ? src[j] : 0);
        v->node_val[i] = src ? be_value(src, sz) : 0;
    }
#undef NEXT
#undef SCALE
#undef PUT
    for (i = 0; i < v->deltas; i++) {       /* this frame's, for the next */
        u32 r = v->delta_ref[i];
        v->delta_prev[i] = (r & REF_PRIOR) ? before(c, i) : now(c, r);
    }
}

/* "WBS1": seq, frame, list id, snapshot bytes, dropped, the game's
   ioctlv, this part's offset and length, the list being received and
   its bytes so far, then the part. */
/* Memory a game's own pointers may name. */
static __attribute__((noinline)) u32 sane(u32 a)
{
    return !(a & 3) && ((a >= 0x80000000 && a < 0x817FFFF0) || (a >= 0x90000000 && a < REGION));
}

/* Where the game's current thread was when this frame's interrupt came:
   its context is the first thing in it (OSThread), SRR0 at 0x198. If the
   game stops without a crash, the last of these says where. */
static u32 running_at(void)
{
    u32 t = *(volatile u32 *)0x800000E4;
    return sane(t) ? *(u32 *)(t + 0x198) : 0;
}

/* ---- The game crashed ------------------------------------------------

   Every exception nobody handles ends in the SDK's
   OSDefaultExceptionHandler, also from within an interrupt. Its first
   four instructions (they save r0-r2 and r6-r31 in the context; the
   others are there already) are replaced by a jump here. This saves the
   same, tells the PC where it happened and how the game got there, with
   its own request through the mailbox and a stack of its own, and goes
   on with the SDK's handler, which stops the game as before. */

static __attribute__((noinline, used)) void crash_report(u32 type, const u32 *ctx)
{
    struct agent_vars *v = V;
    struct ctx c;
    u32 *h = (u32 *)(REGION + R_TX), i, n, sp;

    c.st = v->st;
    c.v = v;
    h[0] = M_WBX1;
    h[1] = v->frame;
    h[2] = type;
#ifndef WB_HOST_TEST
    __asm__ volatile("mfspr %0,18" : "=r"(h[3]));   /* DSISR */
    __asm__ volatile("mfspr %0,19" : "=r"(h[4]));   /* DAR */
#endif
    h[5] = ctx[0x198 / 4];                          /* SRR0: where */
    h[6] = ctx[0x19C / 4];                          /* SRR1 */
    for (i = 0; i < 36; i++) h[7 + i] = ctx[i];     /* r0-r31, CR, LR, CTR, XER */
    for (n = 43, sp = ctx[1]; n < 67 && sane(sp); n++) {   /* the callers */
        u32 up = *(u32 *)sp;
        if (!sane(up) || up <= sp)
            break;
        h[n] = *(u32 *)(up + 4);
        sp = up;
    }
    for (i = 0; i < 3; i++) {                       /* three times: it is only UDP */
        volatile u32 wait;
        for (wait = 0; wait < 2000; wait++) {       /* 1: the mailbox was busy */
            prepare(&c, 0, (u8 *)h, n * 4);
            if (ipc_ioctlv(&v->send_req, c.st->top, SO_SENDTO, 2, 0, v->send_vec[0]) != 1)
                break;
        }
        for (wait = 0; wait < 10000000; wait++) {}
    }
}

void crash_entry(void);
__asm__(".text\n.globl crash_entry\ncrash_entry:\n"
        "stw 0,0(4)\nstw 1,4(4)\nstw 2,8(4)\nstmw 6,24(4)\n"
        "mr 30,3\nmr 31,4\n"
        "lis 1,crash_stack@ha\naddi 1,1,crash_stack@l\n"
        "bl crash_report\n"
        "lis 5,crash_back_at@ha\nlwz 5,crash_back_at@l(5)\nmtctr 5\n"
        "mr 3,30\nmr 4,31\nlwz 0,0(4)\nlwz 1,4(4)\nlwz 2,8(4)\nlmw 6,24(4)\n"
        "bctr\n");
/* the end of the send buffer (its start holds the report), and V->crash_back */
#define CRASH_BACK_AT 0x935D3D50
__asm__(".globl crash_stack\n.set crash_stack,0x935D0FB0\n.globl crash_back_at\n.set crash_back_at,0x935D3D50\n");

/* Puts the jump in: the default handler is what the exception table
   (0x80003000) has for a bad memory access, unless the game changed it. */
static void crash_hook(struct agent_vars *v)
{
    static const u32 was[4] = {0x90040000, 0x90240004, 0x90440008, 0xBCC40018};
    u32 *f = *(u32 **)0x80003008, i, to = (u32)crash_entry;

    if (!sane((u32)f))
        return;
    for (i = 0; i < 4; i++)
        if (f[i] != was[i])
            return;
    v->crash_back = (u32)(f + 4);
    dc_flush(&v->crash_back, 4);
    f[0] = 0x3CA00000 | (to >> 16);        /* lis r5: saved already, free here */
    f[1] = 0x60A50000 | (to & 0xFFFF);     /* ori r5,r5 */
    f[2] = 0x7CA903A6;                     /* mtctr r5: CTR too */
    f[3] = 0x4E800420;                     /* bctr */
    ic_invalidate(f, 16);
}

static void head(struct ctx *c, u8 *pkt, u32 off, u32 len)
{
    struct agent_vars *v = c->v;
    u32 *h = (u32 *)pkt;

    h[0] = M_WBS1;
    h[1] = v->seq;
    h[2] = v->frame;
    h[3] = v->list_id;
    h[4] = v->values;
    h[5] = running_at();
    h[6] = v->ioctlv;
    h[7] = off;
    h[8] = len;
    h[9] = v->got_id;
    h[10] = v->got;
}

static u32 hash(const u8 *p, u32 n)
{
    u32 h = 2166136261u, i;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

/* "WBD1": the WBS1 header with h[7] = blocks in it, h[8] = the seq it
   follows, then per block its index (u16) and its bytes (BLK, fewer for
   the last). 0 when it does not fit one packet: send the whole one. */
static u32 delta(struct ctx *c)
{
    struct agent_vars *v = c->v;
    u8 *o = c->tx + HEAD, *end = c->tx + TX_MAX;
    u32 nblk = (v->values + BLK - 1) / BLK, b, n = 0, fits = 1, i;

    for (b = 0; b < nblk; b++) {
        const u8 *p = c->slots + (b / BLK_PER_PART) * TX_MAX + HEAD + (b % BLK_PER_PART) * BLK;
        u32 len = v->values - b * BLK < BLK ? v->values - b * BLK : BLK;
        u32 h = hash(p, len);

        if (h == v->bhash[b])
            continue;
        v->bhash[b] = h;
        if (!fits || o + 2 + len > end) {
            fits = 0;            /* keep hashing: the whole snapshot goes */
            continue;
        }
        *o++ = (u8)(b >> 8);
        *o++ = (u8)b;
        for (i = 0; i < len; i++) *o++ = p[i];
        n++;
    }
    if (!fits)
        return 0;
    head(c, c->tx, 0, 0);
    ((u32 *)c->tx)[0] = M_WBD1;
    ((u32 *)c->tx)[7] = n;
    ((u32 *)c->tx)[8] = v->seq - 1;
    return (u32)(o - c->tx);
}

static void send_frame(struct ctx *c)
{
    struct agent_vars *v = c->v;
    u32 k, off, len;

    if (v->ioctlv) {
        u32 d;

        take(c);
        v->seq++;
        d = delta(c);
        if (d && !v->need_key && v->frame - v->last_key < KEY_EVERY) {
            if (!send_now(c, c->tx, d))
                v->need_key = 1;
            return;
        }
        /* The whole snapshot, every part this frame, one after another.
           (delta() has every block's hash up to date.) */
        v->last_key = v->frame;
        for (k = 0, off = 0; off < v->values; k++, off += len) {
            u8 *pkt = c->slots + k * TX_MAX;

            len = v->values - off < PART_MAX ? v->values - off : PART_MAX;
            head(c, pkt, off, len);
            prepare(c, k, pkt, HEAD + len);
        }
        v->chain_n = k;
        v->need_key = !send_prepared(c);
        return;
    }
    if (v->snap_off == 0) {      /* a part a frame */
        take(c);
        v->seq++;
    }
    k = v->snap_off / PART_MAX;
    len = v->values - v->snap_off < PART_MAX ? v->values - v->snap_off : PART_MAX;
    head(c, c->slots + k * TX_MAX, v->snap_off, len);
    if (!send_now(c, c->slots + k * TX_MAX, HEAD + len))
        return;                 /* not sent: the same part next frame */
    v->snap_off += len;
    if (v->snap_off >= v->values)
        v->snap_off = 0;
}

/* "WBB1": version, frame, list in use, list being received and its
   bytes so far, last bad list, sent, dropped, errors. */
static void send_beat(struct ctx *c)
{
    struct agent_vars *v = c->v;
    u32 *h = (u32 *)c->tx;
    h[0] = M_WBB1;
    h[1] = WB_VERSION;
    h[2] = v->frame;
    h[3] = v->list_id;
    h[4] = v->got_id;
    h[5] = v->got;
    h[6] = v->bad_list;
    h[7] = v->sent;
    h[8] = v->dropped;
    h[9] = v->errors;
    h[10] = v->ioctlv;
    h[11] = v->stalls;
    h[12] = v->reconnects;
    h[13] = (u32)v->rc_err;
    h[14] = v->rc_fail;
    h[15] = v->rc_why;
    h[16] = v->rc_from ? v->frame - v->rc_from : 0;   /* frames it took */
    h[17] = v->scan;
    h[18] = v->scan_best;
    h[19] = v->scan_where;
    send_now(c, c->tx, 80);
}

/* ---- Getting the connection back ------------------------------------

   Some games reset the Wii's network, or a send's answer never comes
   back; the agent then hears nothing more from IOS about its socket.
   When sends stop getting through it opens a new socket, and when that
   fails it brings the network up from the start, as the stub did. These
   are rare, so they are its own requests through the IPC mailbox, in the
   stub's request slot (unused once the agent runs). Then it tells the
   PC what happened (WBB1). */

#define SO_CLOSE 3
#define RC_STALL 1   /* why: a send never came back */
#define RC_FAIL  2   /* sends kept failing */

#if AGENT_TEST != 3
static void rc_start(struct ctx *c, u32 why)
{
    struct agent_vars *v = c->v;

    v->rc_phase = 1;
    v->rc_out = 0;
    v->rc_wait = v->frame;
    v->rc_tries = 0;
    v->rc_why = why;
    v->rc_from = v->frame;
    v->rx_busy = 0;              /* that receive is not coming back either */
    v->tx_pend = v->tx_done = v->tx_own = 0;
    v->chain_n = 0;
}

static void rc_fail(struct agent_vars *v, s32 res)
{
    v->rc_fail = v->rc_phase;
    v->rc_err = res;
    v->rc_phase = 1;             /* start over in five seconds */
    v->rc_wait = v->frame + 300;
}

static void rc_step(struct ctx *c)
{
    struct agent_vars *v = c->v;
    struct wb_stub *st = c->st;
    struct ios_req *req = (struct ios_req *)(st->region + R_STUB_REQ);
    u32 *io = (u32 *)(st->region + R_IO);
    s32 rc, res;

    light((v->frame % 16) < 8);  /* fast blink, as when the stub brings the network up */
    if (v->rc_out) {
        if (!ipc_done(req))
            return;
        v->rc_out = 0;
        res = req->result;
        switch (v->rc_phase) {
        case 1: v->rc_phase = 2; break;                      /* the old socket closed (or not) */
        case 2:
            if (res >= 0) { st->sock = res; goto done; }
            v->rc_phase = 3;                                 /* no socket: bring it all up again */
            break;
        case 3:
            if (res >= 0) { st->kd = res; v->rc_phase = 4; }
            else v->rc_phase = 6;
            break;
        case 4: v->rc_phase = 5; break;
        case 5: v->rc_phase = 6; break;
        case 6:
            if (res < 0) { rc_fail(v, res); break; }
            st->top = res;
            v->rc_phase = 7;
            break;
        case 7: v->rc_phase = 8; break;
        case 8:
            if (res == 0) {                                  /* no address yet */
                if (++v->rc_tries > 60) { rc_fail(v, 0); break; }
                v->rc_wait = v->frame + 60;
                break;
            }
            st->ip = (u32)res;
            v->rc_phase = 9;
            break;
        case 9:
            if (res < 0) { rc_fail(v, res); break; }
            st->sock = res;
            goto done;
        }
        return;
    }
    if ((s32)(v->frame - v->rc_wait) < 0)
        return;
    switch (v->rc_phase) {
    case 1:
        io[0] = (u32)st->sock;
        rc = ipc_ioctl(req, st->top, SO_CLOSE, io, 4, 0, 0);
        break;
    case 2: case 9:
        io[0] = AF_INET;
        io[1] = SOCK_DGRAM;
        io[2] = 0;
        rc = ipc_ioctl(req, st->top, SO_SOCKET, io, 12, 0, 0);
        break;
    case 3: rc = ipc_open(req, (const char *)(st->region + R_PATH_KD), 0); break;
    case 4: rc = ipc_ioctl(req, st->kd, KD_STARTUP_SOCKET, 0, 0, io, 32); break;
    case 5: rc = ipc_close(req, st->kd); break;
    case 6: rc = ipc_open(req, (const char *)(st->region + R_PATH_TOP), 0); break;
    case 7: rc = ipc_ioctl(req, st->top, SO_STARTUP, 0, 0, 0, 0); break;
    default: rc = ipc_ioctl(req, st->top, SO_GETHOSTID, 0, 0, 0, 0); break;
    }
    if (rc == 0)
        v->rc_out = 1;
    else if (rc != 1)            /* 1: the mailbox was busy, again next frame */
        rc_fail(v, rc);
    return;
done:
    v->rc_phase = 0;
    v->reconnects++;
    v->report = 1;
    v->need_key = 1;
    v->good_at = v->frame;
}
#else   /* the watching agent has no room for it */
static void rc_start(struct ctx *c, u32 why) { (void)c; (void)why; }
static void rc_step(struct ctx *c) { (void)c; }

/* ---- The watching agent (--wii-watch) ---------------------------------

   The agent runs when the game shows a picture, so it stops with the
   game. This one also takes the video interrupt (24 in the SDK's handler
   table at 0x80003040), which goes on: when no picture came for three
   seconds it sends every thread of the game: what state it is in, where,
   what it waits for and its callers. Six times, a second apart. The
   disc light blinks quickly once IOS took a report, slowly while IOS
   takes none, and not at all when the interrupt stopped too. While the
   game runs it sends the same every 8 pictures: xerabora logs the last
   ones when the Wii goes silent. */
#define VI_HANDLER   (*(volatile u32 *)0x800030A0)
#define THREADS      (*(volatile u32 *)0x800000DC)
#define THREAD_WORDS 16
#define MAX_THREADS  22

typedef void (*intr_fn)(s32 intr, void *context);

/* Every thread, into h. me: the stack of the one that is running, 0 when
   an interrupt stopped it (its context is saved then). The length. */
static u32 threads(u32 *h, u32 me)
{
    struct agent_vars *v = V;
    u32 *o = h + 8, t, n, i;

    for (n = 0, t = THREADS; n < MAX_THREADS && sane(t); n++, o += THREAD_WORDS) {
        const u32 *th = (const u32 *)t;
        u32 sp = me && t == *(volatile u32 *)0x800000E4 ? me : th[1];

        o[0] = t;
        o[1] = th[0x2C8 / 4];           /* state, flags */
        o[2] = th[0x2CC / 4] << 16 | (th[0x2D0 / 4] & 0xFFFF);   /* suspended, priority */
        o[3] = th[0x198 / 4];           /* where */
        o[4] = th[0x84 / 4];            /* LR */
        o[5] = th[0x2DC / 4];           /* the queue it waits in */
        o[6] = th[0x308 / 4];           /* the end of its stack: 0xDEADBABE is there unless it ran over */
        o[6] = sane(o[6]) ? *(u32 *)o[6] : 0;
        for (i = 7; i < THREAD_WORDS; i++) {
            u32 up = sane(sp) ? *(u32 *)sp : 0;
            o[i] = sane(up) && up > sp ? *(u32 *)(up + 4) : 0;
            sp = o[i] ? up : 0;
        }
        t = th[0x2FC / 4];
    }
    h[0] = M_WBW1;
    h[1] = v->frame;
    h[2] = v->quiet;
    h[3] = IPC_CTRL;
    h[4] = v->tx_pend << 16 | v->tx_done << 8 | v->rx_busy << 4 | v->rx_cb;
    h[5] = v->sent;
    h[6] = v->errors;
    h[7] = n;
    return 32 + n * THREAD_WORDS * 4;
}

static void watch_retrace(s32 intr, void *context)
{
    struct agent_vars *v = V;
    u32 *h = (u32 *)(REGION + R_TX);
    struct ctx c;

    ((intr_fn)v->crash_back2)(intr, context);
    v->quiet++;
    if (v->quiet < 180)
        return;
    light((v->quiet & (v->reports ? 4 : 32)) != 0);   /* quick once IOS took a report, slow until then */
    if (v->reports >= 6 || v->quiet < 180 + 60 * v->reports)
        return;
    c.st = v->st;
    c.v = v;
    prepare(&c, 0, (u8 *)h, threads(h, 0));
    if (ipc_ioctlv(&v->send_req, c.st->top, SO_SENDTO, 2, 0, v->send_vec[0]) == 0)
        v->reports++;                   /* else again next retrace */
}
#endif

/* Test builds, to find what a game does not like (the PC picks one):
     AGENT_TEST 1  only the light, no IOS at all: a slow blink
     AGENT_TEST 2  heartbeats only, no receive: a flash a second
     AGENT_TEST 3  the watching agent: see watch_retrace() */

void agent_frame(struct wb_stub *st)
{
    /* Where delta_prev is, for the PC: the list can read it like any
       other memory. (A symbol only: no code.) */
    __asm__(".globl delta_prev_at\n.set delta_prev_at, %c0" : : "i"(REGION + R_AGENT_DATA +
            __builtin_offsetof(struct agent_vars, delta_prev)));
    struct ctx c;
    struct agent_vars *v;

    c.st = st;
    c.v = v = (struct agent_vars *)(st->region + R_AGENT_DATA);
    c.list = (u8 *)(v + 1);
    c.rx = (u8 *)(st->region + R_RX);
    c.tx = (u8 *)(st->region + R_TX);
    c.slots = (u8 *)(st->region + R_SLOTS);

    if (v->ready != 0x57424147) {           /* "WBAG": first frame */
        u32 i;
        for (i = 0; i < sizeof(*v) / 4; i++) ((u32 *)v)[i] = 0;
        v->ready = 0x57424147;
        v->st = st;
        crash_hook(v);
#if AGENT_TEST == 3
        if (sane(VI_HANDLER)) {
            v->crash_back2 = VI_HANDLER;
            VI_HANDLER = (u32)watch_retrace;
        }
#endif
    }
    v->frame++;
    v->quiet = 0;
    if (AGENT_TEST == 1) {
        light((v->frame % 120) < 60);
        return;
    }
    if (v->frame == 1)
        v->good_at = 1;
    if (v->rc_phase) {
        rc_step(&c);
        return;
    }
    light(!v->list_id && (v->frame % 60) < 6);   /* a flash a second without a list */

    if (v->scan == 1) {
        scan_step(&c);
        if (v->scan == 2)
            v->last_beat = v->frame - 60;        /* tell the PC now */
    }

    if (v->rx_busy && (v->rx_game ? v->rx_cb : (u32)ipc_done(&v->recv_req))) {
        s32 n = v->rx_game ? v->rx_result : v->recv_req.result;
        v->rx_busy = 0;
        if (n > 0)
            got_packet(&c, (u32)n);
    }
    if (!v->rx_busy && AGENT_TEST != 2)
        post_recv(&c);

    if (v->tx_pend) {            /* the last frame's sends still going: skip this one */
        if (v->tx_own ? !ipc_done(&v->send_req) : (v->tx_done & v->tx_pend) != v->tx_pend) {
            if (v->list_id)
                v->dropped++;
            if (v->frame - v->tx_at < 90)
                return;
            /* a second and a half without an answer: it is not coming */
            v->stalls++;
            if (v->tx_own) {
                rc_start(&c, RC_STALL);   /* our own request is still out: start afresh */
                return;
            }
            v->tx_pend = v->tx_done = 0;
            v->chain_n = 0;
            v->need_key = 1;
            if (v->frame - v->good_at > 180) {
                rc_start(&c, RC_STALL);
                return;
            }
        } else {
            if (v->tx_own) {
                if (v->send_req.result < 0)
                    v->errors++;
                else
                    v->good_at = v->frame;
            }
            v->tx_pend = 0;
            v->tx_done = 0;
            v->tx_own = 0;
        }
    }
    if (v->frame - v->good_at > 300) {   /* five seconds and nothing got through */
        rc_start(&c, RC_FAIL);
        return;
    }
    if (v->report) {                     /* back: say what happened */
        v->report = 0;
        send_beat(&c);
        return;
    }
    if (v->dump_len) {                         /* "WBN1": address, length, the bytes */
        u32 *h = (u32 *)c.tx, i;
        u32 a = v->dump_addr, n = v->dump_len;
        const u8 *p = ((a >= 0x80000000 && a + n <= 0x81800000) || (a >= 0x90000000 && a + n <= 0x80000000 + MEM2_END))
                          ? (const u8 *)a : 0;
        h[0] = M_WBN1;
        h[1] = v->dump_addr;
        h[2] = v->dump_len;
        for (i = 0; i < v->dump_len; i++) c.tx[12 + i] = p ? p[i] : 0;
        if (send_now(&c, c.tx, 12 + v->dump_len))   /* else the mailbox was busy: again next frame */
            v->dump_len = 0;
        return;
    }
#if AGENT_TEST == 3
    if (v->list_id && v->frame % 8 == 0) {      /* what the game is doing, often */
        send_now(&c, c.tx, threads((u32 *)c.tx, (u32)__builtin_frame_address(0)));
        return;
    }
#endif
    if (v->list_id)
        send_frame(&c);
    else if (v->frame == 1 || v->frame - v->last_beat >= (v->got_id ? 2u : 30u)) {   /* often while a list comes */
        v->last_beat = v->frame;
        send_beat(&c);
    }
}

_Static_assert(REGION + R_TX + TX_MAX - 16 == 0x935D0FB0, "crash_stack");
_Static_assert(REGION + R_AGENT_DATA + __builtin_offsetof(struct agent_vars, crash_back) == CRASH_BACK_AT, "crash_back_at");
_Static_assert(sizeof(struct agent_vars) % 32 == 0, "agent_vars");
_Static_assert(__builtin_offsetof(struct agent_vars, send_params) % 32 == 0, "send_params");
_Static_assert(__builtin_offsetof(struct agent_vars, send_vec) % 32 == 0, "send_vec");
_Static_assert(__builtin_offsetof(struct agent_vars, recv_params) % 32 == 0, "recv_params");
_Static_assert(__builtin_offsetof(struct agent_vars, recv_vec) % 32 == 0, "recv_vec");
_Static_assert(R_SLOTS % 32 == 0, "slots");
_Static_assert(TX_MAX % 32 == 0, "slot size");
_Static_assert(LIST_MAX == 38048, "room for a list and its workspace");
_Static_assert(PART_MAX % BLK == 0, "blocks in parts");
