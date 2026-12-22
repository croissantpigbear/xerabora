/* [new file] wiira stub: a Gecko C0 code, which USB Loader GX RA adds to every
   game it starts (data/binary/wiira_stub.bin there). Nothing in it
   belongs to one game.

   It checks that USB Loader GX kept 64 KB of MEM2 for us (see wiira.h),
   brings up the network with its own IOS requests (ipc.h), asks the PC
   for the agent, piece by piece, and from then on calls it once a frame.

   It runs inside the code handler, linked at address 0 and placed
   wherever the code list puts it: it never uses an absolute address of
   its own. Its state sits in the code's padding, found from `base`;
   what IOS reads and writes is in the region. */

#include "../wiira.h"
#include "../ipc.h"

#define WAIT_FRAMES 600   /* let the game finish starting first */

const struct wb_cfg wb_cfg_block __attribute__((section(".text.cfg"))) = {
    0x57424346, 0, 46464, "/dev/net/kd/request\0/dev/net/ip/top"};

extern char stub_end[];   /* end of the code: the state follows, aligned */

#define R(s, off) ((void *)((s)->region + (off)))
#define REQ(s, i) ((struct ios_req *)R(s, R_STUB_REQ + 96 * (i)))

static inline u32 ld32(u32 a) { return *(volatile u32 *)a; }
static const struct wb_cfg *cfg(struct wb_stub *s) { return (const struct wb_cfg *)s->cfg; }

static void light(u32 on)
{
    if (on) *(volatile u32 *)GPIO_OUT |= SLOT_LED;
    else *(volatile u32 *)GPIO_OUT &= ~SLOT_LED;
}

/* The disc slot light, until the agent runs:
     slow blink (1 a second)   waiting for the game to start
     fast blink                bringing up the network
     a short flash a second    asking the PC for the agent
     N blinks, then a pause    it stopped at step N (it tries again);
                               1 blink: USB Loader GX kept no memory for us */
static void show(struct wb_stub *s)
{
    u32 f = s->frame, on;
    if (s->phase == 0)
        on = (f & 63) < 32;
    else if (s->phase == 99) {
        u32 t = f & 255;
        on = t < 16 * s->err_phase && (t & 15) < 8;
    } else if (s->phase >= 10)
        on = (f & 63) < 6;
    else
        on = (f & 15) < 8;
    light(on);
}

static void fail(struct wb_stub *s, s32 err)
{
    s->err_phase = s->phase;
    s->err = err;
    s->errors++;
    s->phase = 99;
    s->wait = s->frame + 600;   /* start over in ten seconds */
}

/* After a request went to ipc_*: 0 out, 1 mailbox busy (same step next
   frame), else IOS did not take it. */
static void started(struct wb_stub *s, s32 rc, u32 next)
{
    if (rc == 1)
        return;
    if (rc != 0) {
        fail(s, rc);
        return;
    }
    s->busy = 1;
    s->phase = next;
}

static void send_hello(struct wb_stub *s)
{
    const struct wb_cfg *c = cfg(s);
    u32 *o = R(s, R_HELLO), *p = R(s, R_SEND_PARAMS), i;
    iovec *v = R(s, R_SEND_VEC);

    o[0] = M_WBH1;
    o[1] = WB_VERSION;
    o[2] = ld32(0x80000000);     /* game ID */
    o[3] = ld32(0x80000004);
    o[4] = s->frame;
    o[5] = s->ip;
    o[6] = s->have;
    o[7] = s->region + R_AGENT;  /* where the agent goes */
    o[8] = s->errors;
    o[9] = s->err_phase;
    o[10] = (u32)s->err;           /* o[11]: whatever was there */
    for (i = 0; i < 16; i++) p[i] = 0;
    p[0] = (u32)s->sock;
    p[2] = 1;                    /* has a destination */
    p[3] = (8u << 24) | (AF_INET << 16) | (c->pc_port & 0xFFFF);  /* sin_len, sin_family, sin_port */
    p[4] = c->pc_ip;
    v[0].base = o;
    v[0].len = 48;
    v[1].base = p;
    v[1].len = 40;
    started(s, ipc_ioctlv(REQ(s, 0), s->top, SO_SENDTO, 2, 0, v), 10);
}

static void post_recv(struct wb_stub *s)
{
    u32 *p = R(s, R_RECV_PARAMS);
    iovec *v = R(s, R_RECV_VEC);
    s32 rc;

    p[0] = (u32)s->sock;
    p[1] = 0;
    v[0].base = p;
    v[0].len = 8;
    v[1].base = R(s, R_RX);
    v[1].len = RX_MAX;
    v[2].base = 0;               /* no source address wanted */
    v[2].len = 0;
    rc = ipc_ioctlv(REQ(s, 1), s->top, SO_RECVFROM, 1, 2, v);
    if (rc == 0)
        s->rx_busy = 1;
    else if (rc < 0)
        s->errors++;
}

/* "WBA1": total, offset, length, sum of the whole agent's words, entry
   offset, then the bytes. Pieces come in order; anything else is
   ignored and the next hello asks again.

   USB Loader GX RA puts its own copy of the agent there before the game
   starts, with the same head at R_OWN. When the PC would send the same
   one, that copy runs, from the entry the loader gave, and nothing of
   the PC's is taken. When it is another version, or the copy did not
   last, the PC's is loaded over it. */
static void got_packet(struct wb_stub *s, u32 n)
{
    const u32 *in = R(s, R_RX);
    u32 total, off, len, i, sum, *own = R(s, R_OWN);
    u8 *agent = R(s, R_AGENT);
    const u8 *src = (const u8 *)in + 24;

    dc_invalidate(in, n);
    if (n < 24 || in[0] != M_WBA1)
        return;
    total = in[1];
    if (own[1] == total && own[4] == in[4]) {
        in = own;
        s->have = total;
    } else {
        off = in[2];
        len = in[3];
        if (total > AGENT_MAX || off != s->have || len > n - 24 || off + len > total)
            return;
        for (i = 0; i < len; i++) agent[off + i] = src[i];
        s->have = off + len;
    }
    own[1] = 0;                  /* one try */
    s->want = 1;                 /* ask for the next piece now */
    if (s->have < total)
        return;

    for (i = 0, sum = 0; i < total / 4; i++) sum += ((const u32 *)agent)[i];
    if (sum != in[4] || (total & 3) || in[5] >= total) {
        s->have = 0;             /* start the download again */
        return;
    }
    ic_invalidate(agent, total);
#ifndef WB_HOST_TEST
    {
        /* The SDK maps the top of MEM2 for code with IBAT7 (0x93000000,
           8 MB or more: OSMemory.c, BATConfig). If it does not cover our
           block, map the 128 KB around it with IBAT5, which no layout uses. */
        u32 u7;
        __asm__ volatile("mfspr %0,566" : "=r"(u7));
        if ((u7 >> 17) != (0x93000002u >> 17) || (u7 & 0x1FFE) < 0xFE)   /* 0x93000000, 8 MB+, valid */
            __asm__ volatile("isync; mtspr 562,%0; mtspr 563,%1; mtspr 562,%2; isync"
                             : : "r"(0), "r"((REGION & 0x1FFE0000) | 2), "r"((REGION & 0xFFFE0000) | 0xF));
    }
#endif
    s->entry = (u32)agent + in[5];
    s->loaded = 1;
}

/* USB Loader GX lowered the MEM2 arena's end by our 64 KB. */
static u32 find_region(void)
{
    return ld32(MEM2_HI) == REGION ? REGION : 0;
}

void stub_frame(u32 base)
{
    struct wb_stub *s = (struct wb_stub *)((base + (u32)stub_end + 7) & ~7u);

    if (s->ready != 0x57425354) {   /* the block starts zeroed: it is the code's padding */
        s->ready = 0x57425354;
        s->cfg = base + (u32)&wb_cfg_block;
        s->region = find_region();
        if (s->region) {         /* the paths, where IOS can read them */
            const char *p = cfg(s)->paths;
            char *d = R(s, R_PATH_KD);
            u32 i;
            for (i = 0; i < 36; i++) d[i < 20 ? i : i + 12] = p[i];   /* each on its own line */
        }
    }
    s->frame++;

    if (!s->region) {               /* one blink, then a pause: no memory kept for us */
        light((s->frame & 255) < 10);
        return;
    }
    if (s->loaded) {
        ((wb_agent_entry)s->entry)(s);
        return;
    }
    show(s);

    /* a piece of the agent came in */
    if (s->rx_busy && ipc_done(REQ(s, 1))) {
        s32 n = REQ(s, 1)->result;
        s->rx_busy = 0;
        if (n > 0)
            got_packet(s, (u32)n);
        if (s->loaded)
            return;
    }
    if ((s->phase == 10 || s->phase == 12) && !s->rx_busy)   /* the socket is open */
        post_recv(s);

    if (s->busy) {
        if (!ipc_done(REQ(s, 0)))
            return;
        s->busy = 0;
        s->result = REQ(s, 0)->result;
    }

    switch (s->phase) {
    case 0:
        if (s->frame < WAIT_FRAMES) break;
        s->phase = 1;
        /* fall through */
    case 1:
        started(s, ipc_open(REQ(s, 0), R(s, R_PATH_KD), 0), 2);
        break;
    case 2:
        if (s->result < 0) { fail(s, s->result); break; }
        s->kd = s->result;
        s->phase = 3;
        /* fall through */
    case 3:
        started(s, ipc_ioctl(REQ(s, 0), s->kd, KD_STARTUP_SOCKET, 0, 0, R(s, R_IO), 32), 4);
        break;
    case 4:
        started(s, ipc_close(REQ(s, 0), s->kd), 5);
        break;
    case 5:
        started(s, ipc_open(REQ(s, 0), R(s, R_PATH_TOP), 0), 6);
        break;
    case 6:
        if (s->result < 0) { fail(s, s->result); break; }
        s->top = s->result;
        s->phase = 7;
        /* fall through */
    case 7:
        started(s, ipc_ioctl(REQ(s, 0), s->top, SO_STARTUP, 0, 0, 0, 0), 8);
        break;
    case 8:                        /* ask for our address until DHCP gave one */
        if ((s32)(s->frame - s->wait) < 0) break;
        started(s, ipc_ioctl(REQ(s, 0), s->top, SO_GETHOSTID, 0, 0, 0, 0), 9);
        break;
    case 9:
        s->ip = (u32)s->result;
        if (s->ip == 0) {
            s->wait = s->frame + 60;
            s->phase = 8;
            break;
        }
        {
            u32 *io = R(s, R_IO);
            io[0] = AF_INET;
            io[1] = SOCK_DGRAM;
            io[2] = 0;
            started(s, ipc_ioctl(REQ(s, 0), s->top, SO_SOCKET, io, 12, 0, 0), 11);
        }
        break;
    case 10:                       /* a hello went out */
        if (s->result < 0) s->errors++;
        s->wait = s->frame + 60;
        s->phase = 12;
        break;
    case 11:
        if (s->result < 0) { fail(s, s->result); break; }
        s->sock = s->result;
        s->phase = 12;
        s->want = 1;
        break;
    case 12:
        if (s->want || (s32)(s->frame - s->wait) >= 0) {
            s->want = 0;
            send_hello(s);
        }
        break;
    case 99:
        if ((s32)(s->frame - s->wait) >= 0) s->phase = 0;
        break;
    }
}

_Static_assert(sizeof(struct ios_req) == 96, "ios_req");
_Static_assert(sizeof(struct wb_stub) == 80, "make_dev.py STUB_STATE");
