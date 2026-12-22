/*
  [WII] New in this fork: the Wii as a console (see wii.h). The protocol was worked out against
  the real thing.

  The agent first makes its own IOS requests. Some games do not take
  those every frame (Donkey Kong Country Returns froze loading a save),
  so the agent is moved onto the game's own IOS_IoctlvAsync as soon as
  we know where that is: Super Mario Galaxy's is known from its
  decompilation, its code is read once as a fingerprint, and in other
  games the same function is found by reading their code with WBM1 and
  comparing, linking-dependent bits masked. What was found is kept in
  the config directory's "wii" file.
*/

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "wii.h"
#include "wii_data.h"
#include "log.h"
#ifndef _WIN32
#include <unistd.h>
#endif
#include "snapshot.h"
#include "raweb.h"
#include "wiihash.h"
#include "watchlist.h"
#include "console.h"

#define M_WBH1 0x57424831u
#define M_WBQ1 0x57425131u /* a loader on the network looking for this PC */
#define M_WBR1 0x57425231u /* the answer */
#define M_WBA1 0x57424131u
#define M_WBB1 0x57424231u
#define M_WBL1 0x57424C31u
#define M_WBS1 0x57425331u
#define M_WBD1 0x57424431u
#define M_WBF1 0x57424631u
#define M_WBM1 0x57424D31u
#define M_WBN1 0x57424E31u
#define M_WBX1 0x57425831u /* the game crashed */
#define M_WBW1 0x57425731u /* the game got stuck: its threads */
#define M_WBG1 0x57424731u /* USB Loader GX: what does RA have for these games? */
#define M_WBP1 0x57425031u /* the answer: titles and progress */
#define M_WBK1 0x57424B31u /* USB Loader GX: the disc it is about to start */
#define M_WBV1 0x57425631u /* the answer: does RA know it? */
#define M_WBI1 0x57424931u /* the agent looks for IOS_IoctlvAsync itself */

#define PIECE 1024           /* agent and list bytes in one packet */
#define SNAP_HEAD 44         /* a WBS1 packet's header */
#define SNAP_PART (1472 - SNAP_HEAD)
#define SNAP_MAX WII_AGENT_SNAP
#define ENTRIES_MAX WII_AGENT_ENTRIES
#define SNAP_BLK 28          /* a WBD1 block */
#define NODES_MAX 4096 /* and the client's, RA_NODE_MAX_WII */

/* ---- What is known about games -------------------------------------- */

#define REF_LEN 0xE4         /* IOS_IoctlvAsync in Super Mario Galaxy */
#define SCAN_LO 0x80004000u
#define SCAN_HI 0x80800000u
#define BLOCK   0x10000u
#define CHUNK   1400u
#define MAX_GAMES 256
#define XENO_INIT     0x804366B0u /* Xenoblade's mtl::MemManager::initialize: has its end of MEM2 */
#define XENO_INIT_LEN 0x2C8u
#define XENO_POOLS    0x80653EE0u /* its memory pools, 0x70 bytes each: MEM1, MEM2 */
#define XENO_POOLS_LEN 0xE0u

struct known
{
    char id[7];
    unsigned int ioctlv; /* 0: looked, not there */
};

/* From Petari (Super Mario Galaxy) and from finding it on a real Wii. */
static const struct known g_builtin[] = {
    {"RMGE01", 0x804D33EC}, {"RMGP01", 0x804D33EC}, {"SF8E01", 0x804E3500}, {"RM3E01", 0x80505384},
};
#define REF_GAME_ADDR 0x804D33ECu /* where the fingerprint is read from in RMGE01/RMGP01 */

static struct known g_found[MAX_GAMES];
static int g_nfound;
static unsigned char g_ref[REF_LEN];
static int g_have_ref;

/* Images RA was asked about: an image's own hash, and RA's hash of that disc
   (the same, or another where the image leaves part of the disc out). */
static struct disc { char hash[33], ra[33]; } g_discs[MAX_GAMES];
static int g_ndiscs;

static int state_path(char *out, size_t size)
{
    char dir[512];

    if (platform_config_dir(dir, sizeof(dir)) != 0)
        return -1;
#ifdef _WIN32
    snprintf(out, size, "%s\\wii", dir);
#else
    snprintf(out, size, "%s/wii", dir);
#endif
    return 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void wii_init(void)
{
    char path[600], line[700];
    FILE *f;

    g_nfound = 0;
    g_have_ref = 0;
    if (state_path(path, sizeof(path)) != 0 || (f = fopen(path, "r")) == NULL)
        return;
    while (fgets(line, sizeof(line), f) != NULL) {
        char id[16];
        unsigned int a;

        if (strncmp(line, "ref ", 4) == 0 && strlen(line) >= 4 + 2 * REF_LEN) {
            int i, ok = 1;

            for (i = 0; i < REF_LEN && ok; i++) {
                int h = hexval(line[4 + 2 * i]), l = hexval(line[5 + 2 * i]);

                ok = h >= 0 && l >= 0;
                g_ref[i] = (unsigned char)(h << 4 | l);
            }
            g_have_ref = ok;
        } else if (sscanf(line, "ioctlv %6s %x", id, &a) == 2 && g_nfound < MAX_GAMES) {
            id[6] = '\0';
            memcpy(g_found[g_nfound].id, id, 7);
            g_found[g_nfound++].ioctlv = a;
        } else if (g_ndiscs < MAX_GAMES &&
                   sscanf(line, "disc %32s %32s", g_discs[g_ndiscs].hash, g_discs[g_ndiscs].ra) == 2) {
            g_ndiscs++;
        }
    }
    fclose(f);
}

static void state_save(void)
{
    char path[600];
    FILE *f;
    int i;

    if (state_path(path, sizeof(path)) != 0 || (f = fopen(path, "w")) == NULL)
        return;
    if (g_have_ref) {
        fputs("ref ", f);
        for (i = 0; i < REF_LEN; i++)
            fprintf(f, "%02x", g_ref[i]);
        fputc('\n', f);
    }
    for (i = 0; i < g_nfound; i++)
        fprintf(f, "ioctlv %s %08x\n", g_found[i].id, g_found[i].ioctlv);
    for (i = 0; i < g_ndiscs; i++)
        fprintf(f, "disc %s %s\n", g_discs[i].hash, g_discs[i].ra);
    fclose(f);
}

/* 1 with *addr when known (0: looked, not there), 0 when never looked. */
static int known_ioctlv(const char *id, unsigned int *addr)
{
    size_t i;

    for (i = 0; i < (size_t)g_nfound; i++)
        if (strcmp(g_found[i].id, id) == 0) {
            *addr = g_found[i].ioctlv;
            return 1;
        }
    for (i = 0; i < sizeof(g_builtin) / sizeof(g_builtin[0]); i++)
        if (strcmp(g_builtin[i].id, id) == 0) {
            *addr = g_builtin[i].ioctlv;
            return 1;
        }
    return 0;
}

static void remember_ioctlv(const char *id, unsigned int addr)
{
    int i;

    for (i = 0; i < g_nfound && strcmp(g_found[i].id, id) != 0; i++)
        ;
    if (i == g_nfound) {
        if (g_nfound >= MAX_GAMES)
            return;
        g_nfound++;
    }
    snprintf(g_found[i].id, sizeof(g_found[i].id), "%s", id);
    g_found[i].ioctlv = addr;
    state_save();
}

/* ---- Finding IOS_IoctlvAsync ----------------------------------------- */

static unsigned int be32(const unsigned char *p)
{
    return (unsigned int)p[0] << 24 | (unsigned int)p[1] << 16 | (unsigned int)p[2] << 8 | p[3];
}

static void put32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

/* An instruction without what linking decides: branch targets and
   16-bit immediates (addresses, small-data offsets). */
static unsigned int insn_mask(unsigned int w)
{
    unsigned int op = w >> 26;

    if (op == 18)
        return w & 0xFC000003u;
    if (op == 16)
        return w & 0xFFFF0003u;
    if ((op >= 7 && op <= 8) || (op >= 10 && op <= 15) || (op >= 24 && op <= 29) || (op >= 32 && op <= 55))
        return w & 0xFFFF0000u;
    return w;
}

static int g_watch;             /* --wii-watch: send the agent that watches */
static int g_finding;           /* the agent is looking in this game */

/* Has the agent look: the fingerprint, over the network once. */
static void ask_find(sock_t sock, const struct sockaddr_in *to);

/* ---- The console ----------------------------------------------------- */

static struct
{
    char game[7];             /* the running game's ID, "" when not known */
    unsigned int agent_sum;
    int hello, pieces;        /* the stub asked for the agent; and for more than its first piece */
    time_t asked;             /* last WBM1/WBF1/WBL1 sent */
    unsigned int want_ref;    /* reading the fingerprint from here */
    unsigned int check;       /* reading what is at the remembered address, to compare */
    unsigned int checked;     /* the address where it is the function */
    int moved;                /* it was not: look for it */
    int reading_id;           /* asked for the game ID at 0x80000000 */
    unsigned char list[64 * 1024];
    int list_len;
    unsigned int list_id;
    int list_refused;         /* the agent refused list_id */
    int said_running, said_values, said_big;
    unsigned int reconnects;
    unsigned int crash_frame;
    int looked_at_end;
    unsigned int pc[4];       /* where the game's thread was, the last frames */
    unsigned char snap[SNAP_MAX]; /* a snapshot coming in parts */
    unsigned int snap_seq, snap_parts;
    unsigned char last[SNAP_MAX];  /* the last whole snapshot, for WBD1 */
    unsigned int last_seq, have_last;
    long long list_sent_ms;   /* when list pieces last went out */
    int said_sending;
    /* The list as the agent has it: what it reads, so the snapshot's
       values can be put back together with their addresses. */
    unsigned int n_ent, n_node, compact;
    unsigned int ent_addr[ENTRIES_MAX];
    unsigned char ent_size[ENTRIES_MAX];
    unsigned short ent_off[ENTRIES_MAX];
    unsigned int node_w[NODES_MAX], node_off[NODES_MAX], node_scale[NODES_MAX], node_val[NODES_MAX];
    unsigned int n_delta, delta_ref[128], delta_prev[128]; /* values from the frame before */
    int prev_ent[128];        /* the entry that reads the agent's own delta_prev, or -1 */
    unsigned char full[49152]; /* the snapshot as the client takes it */
} g;

static long long now_ms(void)
{
#ifdef _WIN32
    return (long long)GetTickCount64();
#else
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

/* Reads back the list just serialized (big-endian, "RAWC", see
   watchlist.c). */
static void parse_list(void)
{
    const unsigned char *b = g.list;
    unsigned int i, at = 16, off = 0, len = (unsigned int)g.list_len;

    g.n_ent = be32(b + 4);
    g.n_node = be32(b + 12);
    g.n_delta = 0;
    if (be32(b) != 0x52415743u || g.n_ent > ENTRIES_MAX || g.n_node > NODES_MAX || 16 + 4 * g.n_ent + 4 > len) {
        g.n_ent = g.n_node = 0;
        return;
    }
    for (i = 0; i < g.n_ent; i++, at += 4) {
        unsigned int e = be32(b + at);

        g.ent_addr[i] = e & 0x1FFFFFFFu;
        g.ent_size[i] = (unsigned char)(e >> 29);
        g.ent_off[i] = (unsigned short)off;
        off += e >> 29;
    }
    g.compact = off;
    g.n_delta = be32(b + at);
    if (g.n_delta > 128 || at + 4 + 4 * g.n_delta > len)
        g.n_delta = 0;
    for (i = 0; i < g.n_delta; i++) {
        g.delta_ref[i] = be32(b + at + 4 + 4 * i);
        g.delta_prev[i] = 0;
        g.prev_ent[i] = -1;
    }
    for (i = 0; i < g.n_ent; i++) {
        unsigned int slot = (g.ent_addr[i] - wii_agent_prev) / 4;

        if (g.ent_addr[i] >= wii_agent_prev && slot < g.n_delta)
            g.prev_ent[slot] = (int)i;
    }
    at += 4 + 4 * g.n_delta;
    for (i = 0; i < g.n_node; i++) {
        unsigned int w;

        if (at + 8 > len) {
            g.n_ent = g.n_node = 0;
            return;
        }
        w = be32(b + at);
        g.node_off[i] = be32(b + at + 4);
        g.node_scale[i] = (w >> 26) & 1 ? be32(b + at + 8) : 1;
        at += (w >> 26) & 1 ? 12 : 8;
        g.node_w[i] = w & ~(1u << 26);   /* width is 5 bits here; term() reads 6, now clear */
        if (!(w & (3u << 28)))            /* sums and their second terms send nothing */
            g.compact += (w >> 13) & 7;
    }
}

static int wii_mapped(unsigned int a, unsigned int n)
{
    return (a + n <= 0x01800000u && a + n >= a) || (a >= 0x10000000u && a + n <= 0x13600000u && a + n >= a); /* as the agent's where() */
}

/* A node word's parent value, as the agent works it out: (value >>
   shift), width bits, times scale. */
/* An entry's or a node's value this frame, by its delta table ref. */
static unsigned int now(const unsigned char *in, unsigned int r)
{
    unsigned int p = r & 0x3FFFFFFFu, pv = 0, j;

    if (r & 0x80000000u)
        return p < g.n_node ? g.node_val[p] : 0;
    if (p < g.n_ent)
        for (j = 0; j < g.ent_size[p]; j++)
            pv = (pv << 8) | in[g.ent_off[p] + j];
    return pv;
}

/* Slot p as the agent has it: from the snapshot when that carries it
   (the slots of a prior read, which a lost packet must not put out of
   step), else as this side has kept it. */
static unsigned int kept(const unsigned char *in, unsigned int p)
{
    return g.prev_ent[p] >= 0 ? now(in, (unsigned int)g.prev_ent[p]) : g.delta_prev[p];
}

/* What slot p of the delta table stands for this frame: the value the
   frame before, or (bit 30) the one before it last changed. */
static unsigned int before(const unsigned char *in, unsigned int p)
{
    if (p >= g.n_delta)
        return 0;
    if ((g.delta_ref[p] & 0x40000000u) && p + 1 < g.n_delta && now(in, g.delta_ref[p]) != kept(in, p + 1))
        return kept(in, p + 1);
    return kept(in, p);
}

static unsigned int term(const unsigned char *in, unsigned int w, unsigned int scale)
{
    unsigned int p = w & 0x0FFF, width = (w >> 21) & 63, pv;

    pv = (w >> 27) & 1 ? before(in, p) : now(in, p | ((w >> 12) & 1 ? 0x80000000u : 0));
    pv >>= (w >> 16) & 31;
    if (width != 0 && width < 32)
        pv &= (1u << width) - 1;
    return pv * scale;
}

/* The agent's snapshot (each entry's bytes, then each node's) as the
   client takes it: the entries' bytes, then per node the address it
   read, little-endian, and four bytes. The addresses come from
   following the same pointers through the same values. */
static int expand(const unsigned char *in, unsigned int bytes)
{
    unsigned int i, j, at, out;

    if (bytes != g.compact)
        return 0;
    at = 0;
    for (i = 0; i < g.n_ent; i++)
        at += g.ent_size[i];
    if (at + g.n_node * 8u > sizeof(g.full))
        return 0;
    memcpy(g.full, in, at);
    out = at;
    for (i = 0; i < g.n_node; i++, out += 8) {
        unsigned int w = g.node_w[i], sz = (w >> 13) & 7;
        unsigned int a;

        a = term(in, w, g.node_scale[i]) + g.node_off[i];
        if ((w >> 28) & 1) {          /* an operation: no read, no bytes; pairs at address 0 */
            unsigned int b = 0, r;

            if (i + 1 < g.n_node) {
                b = g.node_off[i + 1];
                if (!((g.node_w[i + 1] >> 30) & 1))
                    b += term(in, g.node_w[i + 1], g.node_scale[i + 1]);
            }
            switch (w >> 29) {        /* as the agent: + * / % & ^ */
                case 0: r = a + b; break;
                case 1: r = a * b; break;
                case 2: r = b ? a / b : 0; break;
                case 3: r = b ? a % b : 0; break;
                case 4: r = a & b; break;
                default: r = a ^ b; break;
            }
            g.node_val[i] = r;
            memset(g.full + out, 0, 8);
            if (i + 1 < g.n_node) {
                g.node_val[i + 1] = 0;
                memset(g.full + out + 8, 0, 8);
                out += 8;
                i++;
            }
            continue;
        }
        if (!wii_mapped(a, sz))
            a = 0;
        g.full[out] = (unsigned char)a;
        g.full[out + 1] = (unsigned char)(a >> 8);
        g.full[out + 2] = (unsigned char)(a >> 16);
        g.full[out + 3] = (unsigned char)(a >> 24);
        memset(g.full + out + 4, 0, 4);
        memcpy(g.full + out + 4, in + at, sz);
        for (g.node_val[i] = 0, j = 0; j < sz; j++)
            g.node_val[i] = (g.node_val[i] << 8) | in[at + j];
        at += sz;
    }
    for (i = 0; i < g.n_delta; i++)       /* this frame's, for the next */
        g.delta_prev[i] = (g.delta_ref[i] & 0x40000000u) ? before(in, i) : now(in, g.delta_ref[i]);
    return (int)out;
}

void wii_forget_list(void)
{
    g.have_last = 0;
    g.list_len = 0;
}

static void send_to(sock_t sock, const struct sockaddr_in *to, const unsigned char *b, size_t n)
{
    sendto(sock, (const char *)b, (int)n, 0, (const struct sockaddr *)to, sizeof(*to));
}

static void send_words(sock_t sock, const struct sockaddr_in *to, unsigned int a, unsigned int b, unsigned int c, int n)
{
    unsigned char p[12];

    put32(p, a);
    put32(p + 4, b);
    put32(p + 8, c);
    send_to(sock, to, p, (size_t)n * 4);
}

static void ask_find(sock_t sock, const struct sockaddr_in *to)
{
    unsigned char p[16 + REF_LEN];
    int k;

    put32(p, M_WBI1);
    put32(p + 4, SCAN_LO);
    put32(p + 8, SCAN_HI);
    put32(p + 12, REF_LEN / 4);
    for (k = 0; k < REF_LEN; k += 4)
        put32(p + 16 + k, insn_mask(be32(g_ref + k)));
    send_to(sock, to, p, sizeof(p));
    g.asked = time(NULL);
}

static void ask_memory(sock_t sock, const struct sockaddr_in *to, unsigned int addr, unsigned int len)
{
    send_words(sock, to, M_WBM1, addr, len, 3);
    g.asked = time(NULL);
}

static void set_game(const char *id)
{
    if (strcmp(g.game, id) == 0)
        return;
    snprintf(g.game, sizeof(g.game), "%s", id);
    g.want_ref = 0;
    g.check = g.checked = 0;
    g.moved = 0;
    g_finding = 0;
    g.list_len = 0;
    g.list_id = 0;
    g.said_running = g.said_values = g.said_big = 0;
    g.reconnects = 0;
    g.crash_frame = 0;
    g.looked_at_end = 0;
    memset(g.pc, 0, sizeof(g.pc));
}

void wii_watch_agent(void)
{
    g_watch = 1;
}

/* --wii-watch: the last things the game did, while it ran. */
static struct { size_t len; unsigned char data[1472]; } g_samples[4];

static void log_threads(const unsigned char *p, size_t len)
{
    unsigned int n = be32(p + 28), i, k;

    if (be32(p + 8) != 0)
        log_warn("wii: %s got stuck: no picture for %u screen refreshes, last at frame %u", g.game, be32(p + 8), be32(p + 4));
    else
        log_info("wii: %s at frame %u:", g.game, be32(p + 4));
    log_info("wii:   mailbox %08X, agent %08X, %u sent, %u errors, %u threads", be32(p + 12), be32(p + 16),
             be32(p + 20), be32(p + 24), n);
    for (i = 0; i < n && 32 + 64 * (i + 1) <= len; i++) {
        const unsigned char *t = p + 32 + 64 * i;
        unsigned int st = be32(t + 4) >> 16;
        char line[160];
        size_t at = 0;

        line[0] = '\0';
        for (k = 7; k < 16 && be32(t + 4 * k) != 0; k++)
            at += (size_t)snprintf(line + at, sizeof(line) - at, " %08X", be32(t + 4 * k));
        log_info("wii:   %08X %s%s prio %u at %08X lr %08X queue %08X%s from%s", be32(t),
                 st == 1 ? "ready" : st == 2 ? "running" : st == 4 ? "waiting" : st == 8 ? "ended" : "?",
                 be32(t + 8) >> 16 ? " (suspended)" : "", be32(t + 8) & 0xFFFF, be32(t + 12), be32(t + 16),
                 be32(t + 20), be32(t + 24) == 0xDEADBABEu ? "" : " STACK OVERRUN?", line);
    }
}

void wii_link_lost(void)
{
    int k;

    for (k = 3; k >= 0; k--) {
        if (g_samples[k].len != 0)
            log_threads(g_samples[k].data, g_samples[k].len);
        g_samples[k].len = 0;
    }
    if (g.game[0] != '\0' && g.pc[0] != 0)
        log_info("wii: the last frames, %s was at %08X (before: %08X %08X %08X)", g.game, g.pc[0], g.pc[1], g.pc[2], g.pc[3]);
}

/* Gets the agent onto the game's IOS_IoctlvAsync. 1 while busy with it:
   the list waits, so reading the game's code is not slowed by values. */
static int use_game_ioctlv(sock_t sock, const struct sockaddr_in *to, unsigned int agent_ioctlv, int agent_looks)
{
    unsigned int addr = 0;
    int known;

    if (agent_ioctlv != 0 || g.game[0] == '\0')
        return 0;
    if (g.want_ref) {
        /* A request or its answer can be lost: ask again after a second. */
        if (time(NULL) - g.asked >= 1)
            ask_memory(sock, to, g.want_ref, REF_LEN);
        return 1;
    }
    if (g_finding) {            /* until the agent says it has looked: found_by_agent() */
        if (!agent_looks && time(NULL) - g.asked >= 1)
            ask_find(sock, to);
        return 1;
    }
    /* Two revisions of a disc have one ID and the function in different
       places, and calling the wrong place crashes the game. So what is at
       a remembered address is compared with the fingerprint first. */
    if (g.check) {
        if (time(NULL) - g.asked >= 1)
            ask_memory(sock, to, g.check, REF_LEN);
        return 1;
    }
    known = !g.moved && known_ioctlv(g.game, &addr);
    if (!g_have_ref && (strcmp(g.game, "RMGE01") == 0 || strcmp(g.game, "RMGP01") == 0)) {
        g.want_ref = REF_GAME_ADDR;
        ask_memory(sock, to, g.want_ref, REF_LEN);
        return 1;
    }
    if (known && addr != 0 && g_have_ref && g.checked != addr) {
        g.check = addr;
        ask_memory(sock, to, g.check, REF_LEN);
        return 1;
    }
    if (known && addr != 0) {
        if (time(NULL) - g.asked >= 1) {
            log_info("wii: the agent uses %s's IOS_IoctlvAsync at %08X", g.game, addr);
            send_words(sock, to, M_WBF1, addr, 0, 2);
            g.asked = time(NULL);
        }
        return 0;
    }
    if (known)
        return 0; /* looked before, not there: the agent keeps its own requests */
    if (!g_have_ref) {
        log_warn("wii: start Super Mario Galaxy once: it gives the fingerprint that finds "
                 "the IOS function in other games. Until then %s runs on the agent's own requests",
                 g.game);
        remember_ioctlv(g.game, 0);
        return 0;
    }
    log_info("wii: looking for IOS_IoctlvAsync in %s (once for this game; a few seconds)", g.game);
    g_finding = 1;
    ask_find(sock, to);
    return 1;
}

/* A heartbeat from an agent that has looked. */
static void found_by_agent(unsigned int ioctlv, unsigned int best, unsigned int where)
{
    if (!g_finding)
        return;
    g_finding = 0;
    if (ioctlv != 0) {
        log_info("wii: found IOS_IoctlvAsync in %s at %08X", g.game, ioctlv);
    } else {
        log_warn("wii: no IOS_IoctlvAsync found in %s (closest %u of %d instructions, at %08X); "
                 "the agent keeps its own requests", g.game, best, REF_LEN / 4, where);
    }
    remember_ioctlv(g.game, ioctlv);
    g.checked = ioctlv;
    g.moved = 0;
}

static void got_memory(const unsigned char *p, size_t n)
{
    unsigned int addr, len;

    if (n < 12)
        return;
    addr = be32(p + 4);
    len = be32(p + 8);
    if (len > n - 12)
        return;
    p += 12;

    if (addr == XENO_INIT && len == XENO_INIT_LEN) {
        unsigned int i;

        for (i = 0; i + 4 <= len; i += 4)
            if ((be32(p + i) & 0xFC1F0000u) == 0x3C000000u && (be32(p + i) & 0xFFF0u) == 0x9350u)
                log_info("wii: the game's end of MEM2: %08X at %08X (ours starts at 935D0000)", be32(p + i) << 16, addr + i);
        return;
    }
    if (addr == XENO_POOLS && len == XENO_POOLS_LEN) {
        unsigned int i;

        for (i = 0; i < 2; i++, p += 0x70)
            log_info("wii: the game's MEM%u pool: %08X to %08X, %u KB free in it", i + 1, be32(p + 0x10), be32(p + 0x14),
                     be32(p + 0x20) / 1024);
        return;
    }
    if (g.reading_id && addr == 0x80000000u && len >= 6) {
        char id[7];
        int i;

        g.reading_id = 0;
        for (i = 0; i < 6; i++)
            id[i] = (p[i] >= 0x20 && p[i] < 0x7F) ? (char)p[i] : '?';
        id[6] = '\0';
        log_info("wii: the agent is already running %s", id);
        set_game(id);
        return;
    }
    if (g.check && addr == g.check && len == REF_LEN) {
        unsigned int k, hits = 0;

        for (k = 0; k < REF_LEN; k += 4)
            hits += insn_mask(be32(p + k)) == insn_mask(be32(g_ref + k));
        g.check = 0;
        if (hits * 10 >= REF_LEN / 4 * 9) { /* the measure the agent finds it by */
            g.checked = addr;
        } else {
            log_info("wii: IOS_IoctlvAsync is not at %08X in this %s (another version of the game?)", addr, g.game);
            g.moved = 1;
        }
        return;
    }
    if (g.want_ref && addr == g.want_ref && len == REF_LEN) {
        memcpy(g_ref, p, REF_LEN);
        g_have_ref = 1;
        g.want_ref = 0;
        state_save();
        log_info("wii: read IOS_IoctlvAsync from %s: the fingerprint for other games", g.game);
        return;
    }
}

/* Builds the list for the loaded set, and sends it when the agent does
   not have it. */
static void offer_list(sock_t sock, const struct sockaddr_in *to, unsigned int using,
                       unsigned int got_id, unsigned int got, int list_ok)
{
    static unsigned char fresh[sizeof(g.list)];
    int n, off, pieces;

    if (!list_ok)
        return;
    n = watchlist_serialize_wii(fresh, sizeof(fresh));
    if (n <= 0)
        return;
    if (n != g.list_len || memcmp(fresh, g.list, (size_t)n) != 0) {
        memcpy(g.list, fresh, (size_t)n);
        g.list_len = n;
        g.list_id = (g.list_id + 1) | ((unsigned int)time(NULL) << 8);
        g.have_last = 0;
        g.list_refused = 0;
        g.said_values = 0;
        g.said_sending = 0;
        parse_list();
        if ((g.compact > SNAP_MAX || g.n_ent > ENTRIES_MAX || g.n_node > NODES_MAX || g.n_ent == 0 ||
             WII_AGENT_NEEDS(n, g.n_node, g.n_ent) > WII_AGENT_ROOM) && !g.said_big) {
            g.said_big = 1;
            log_warn("wii: this set reads %d addresses and %d pointer chains, %u bytes a frame; the agent "
                     "takes at most %d, %d and %d, and will refuse it", watchlist_count(),
                     watchlist_node_count(), g.compact, ENTRIES_MAX, NODES_MAX, SNAP_MAX);
        } else if (g.compact > SNAP_PART) {
            log_info("wii: %u bytes a frame, in %u packets", g.compact, (g.compact + SNAP_PART - 1) / SNAP_PART);
        }
    }
    if (using == g.list_id || g.list_refused)
        return;
    /* A piece or two at a time, from where the agent has got to: it takes
       one packet a frame, and a burst would overflow its socket. */
    if (now_ms() - g.list_sent_ms < 30)
        return;
    if (!g.said_sending) {
        g.said_sending = 1;
        log_info("wii: sending the watch list, %d bytes (%d addresses, %d pointer chains)",
                 g.list_len, watchlist_count(), watchlist_node_count());
    }
    if (got_id != g.list_id)
        got = 0;
    for (off = (int)got - (int)got % PIECE, pieces = 0; off < g.list_len && pieces < 2; off += PIECE, pieces++) {
        unsigned char p[20 + PIECE];
        int len = g.list_len - off < PIECE ? g.list_len - off : PIECE;

        put32(p, M_WBL1);
        put32(p + 4, g.list_id);
        put32(p + 8, (unsigned int)g.list_len);
        put32(p + 12, (unsigned int)off);
        put32(p + 16, (unsigned int)len);
        memcpy(p + 20, g.list + off, (size_t)len);
        send_to(sock, to, p, (size_t)(20 + len));
    }
    g.list_sent_ms = now_ms();
}

/* The game ID, or a request for it when the agent was already running
   when this client started. */
static int need_game(sock_t sock, const struct sockaddr_in *to)
{
    if (g.game[0] != '\0')
        return 0;
    if (!g.reading_id || time(NULL) - g.asked >= 1) {
        g.reading_id = 1;
        ask_memory(sock, to, 0x80000000u, 8);
    }
    return 1;
}

/* USB Loader GX (our fork) shows RA's titles and the player's progress in
   its game list. "WBG1": version, batch, count, then per game its ID (6
   and 2 zero bytes) and two names for it, 60 bytes each. "WBP1": version,
   batch, state (0: asking RA, wait; 1: here; 2: no Web API key; 3: RA did
   not answer), count, then for each game RA has: ID (8), RA's number,
   unlocked, achievements, RA's title (60). Asking RA blocks for a second
   or two: no game runs while the loader's list is up. */
#define LIST_ASK 128
#define LIST_ANS 80
static void answer_list(sock_t sock, const struct sockaddr_in *to, const unsigned char *p, size_t len)
{
    static struct raweb_game *mine;
    static int n_mine;
    static time_t at;
    unsigned int count = be32(p + 12), i, n = 0, state = 1;
    unsigned char out[20 + LIST_ANS * 16];
    int k;

    if (count > 16 || len < 16 + (size_t)count * LIST_ASK)
        return;
    memset(out, 0, sizeof(out));
    put32(out, M_WBP1);
    put32(out + 4, 1);
    memcpy(out + 8, p + 8, 4);
    if (!raweb_have_credentials()) {
        state = 2;
    } else {
        struct raweb_game g;

        if (at == 0 || time(NULL) - at > 60) {
            send_to(sock, to, out, 20);          /* state 0 */
            if (mine == NULL)
                mine = (struct raweb_game *)calloc(500, sizeof(*mine));
            k = mine != NULL ? raweb_completion_progress(mine, 500) : 0;
            if (k > 0 || at == 0)
                n_mine = k;
            wii_ra_find("-", &g);
            at = time(NULL);
            log_info("wii: USB Loader GX asks for its games' titles and progress");
        }
        if (!wii_ra_known())
            state = 3;
        for (i = 0; i < count && state == 1; i++) {
            const unsigned char *q = p + 16 + i * LIST_ASK;
            unsigned char *o = out + 20 + n * LIST_ANS;
            char t1[61], t2[61];
            unsigned int got = 0;

            snprintf(t1, sizeof(t1), "%.60s", (const char *)q + 8);
            snprintf(t2, sizeof(t2), "%.60s", (const char *)q + 68);
            if (!wii_ra_find(t1, &g) && !wii_ra_find(t2, &g))
                continue;
            for (k = 0; k < n_mine; k++)
                if (mine[k].id == g.id)
                    got = mine[k].awarded > mine[k].awarded_hardcore ? mine[k].awarded : mine[k].awarded_hardcore;
            memcpy(o, q, 6);
            put32(o + 8, g.id);
            put32(o + 12, got);
            put32(o + 16, g.achievements);
            snprintf((char *)o + 20, 60, "%.59s", g.title);
            for (k = (int)strlen((char *)o + 20); k > 0 && k >= 59 && (o[20 + k - 1] & 0x80); k--)
                o[20 + k - 1] = 0;               /* not half a letter at the end */
            n++;
        }
    }
    put32(out + 12, state);
    put32(out + 16, n);
    send_to(sock, to, out, 20 + n * LIST_ANS);
}

/* RA's hash for an image, from an earlier answer of RA's; NULL when it was
   not asked. */
static const char *disc_known(const char *hash)
{
    int i;

    for (i = 0; i < g_ndiscs; i++)
        if (strcmp(g_discs[i].hash, hash) == 0)
            return g_discs[i].ra;
    return NULL;
}

static void disc_remember(const char *hash, const char *ra)
{
    if (disc_known(hash) != NULL)
        return;
    if (g_ndiscs == MAX_GAMES) {        /* the oldest makes room */
        memmove(g_discs, g_discs + 1, sizeof(g_discs) - sizeof(g_discs[0]));
        g_ndiscs--;
    }
    snprintf(g_discs[g_ndiscs].hash, 33, "%s", hash);
    snprintf(g_discs[g_ndiscs].ra, 33, "%s", ra);
    g_ndiscs++;
    state_save();
}

/* USB Loader GX RA says which disc it is about to start: "WBK1", version, ID
   (8), revision, whether the image holds all that RA's hash covers, the hash
   (16 bytes), the disc's title and the loader's (64 each). From here on that
   is this ID's hash: a game swapped for another revision, or a changed copy,
   is no longer taken for the one seen before. Only an image with parts left
   out (a WBFS without the update partition) may stand for RA's hash of the
   same region and revision; a whole one that RA does not know stays unknown.

   "WBV1" back: version, ID (8), state (0: asking RA, wait; 1: RA knows it; 2:
   the same disc, parts left out; 3: another version; 4: no set; 5: could not
   be asked; 6: this version, but not a copy RA knows), RA's game, a text: the
   versions RA has a set for. Asking RA blocks, as in answer_list(). */
static void answer_disc(sock_t sock, const struct sockaddr_in *to, const unsigned char *p)
{
    unsigned char out[224];
    char id[7], hash[33], ra[33], label[96], supported[200], t1[65], t2[65];
    int rev = (int)be32(p + 16), whole = be32(p + 20) != 0, i, r = -1;
    unsigned int state, game = 0;
    const char *had, *known;

    for (i = 0; i < 6; i++) {
        id[i] = (char)p[8 + i];
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'A' && id[i] <= 'Z')))
            return;
    }
    id[6] = '\0';
    for (i = 0; i < 16; i++)
        snprintf(hash + 2 * i, 3, "%02x", p[24 + i]);
    snprintf(t1, sizeof(t1), "%.64s", (const char *)p + 104);
    snprintf(t2, sizeof(t2), "%.64s", (const char *)p + 40);
    memset(out, 0, sizeof(out));
    put32(out, M_WBV1);
    put32(out + 4, 1);
    memcpy(out + 8, id, 6);
    supported[0] = '\0';

    known = disc_known(hash);
    if (known != NULL) {
        state = strcmp(known, hash) == 0 ? 1 : 2;
        console_remember_game(id, known);
    } else {
        had = console_hash_for(id);
        if (raweb_have_credentials()) {
            send_to(sock, to, out, 24);          /* state 0 */
            r = wii_ra_check(id, rev, t1, t2, hash, ra, label, &game, supported, sizeof(supported));
        }
        if (r == 2 || (r == 1 && !whole)) {
            state = r == 2 ? 1 : 2;
            disc_remember(hash, ra);
            console_remember_game(id, ra);
            log_info("wii: %s is %s%s", id, label, r == 1 ? " (without the system update, as USB Loader GX keeps it: normal)" : "");
        } else {
            state = r == 1 ? 6 : r == 0 ? 3 : r == -2 ? 4 : 5;
            /* not asked: what --wii-hash found for a trimmed image stays */
            if (r != -1 || whole || had == NULL)
                console_remember_game(id, hash);
            if (state == 3 || state == 6)
                log_warn("wii: %s, revision %d: %s. RetroAchievements has a set for %s", id, rev,
                         state == 3 ? "not a version it supports" : "not a copy it knows (modified, or a bad one)", supported);
            else if (state == 4)
                log_info("wii: RetroAchievements has no set for %s (%s)", id, t2);
            else
                log_info("wii: could not ask RetroAchievements about %s's disc%s", id,
                         raweb_have_credentials() ? "" : ": no Web API key saved");
        }
    }
    put32(out + 16, state);
    put32(out + 20, game);
    snprintf((char *)out + 24, sizeof(out) - 24, "%.198s", supported);
    send_to(sock, to, out, sizeof(out));
}

int wii_serve(sock_t sock, const char *pkt, size_t len, const struct sockaddr_in *from,
              int list_ok, char *serial, size_t serial_size)
{
    const unsigned char *p = (const unsigned char *)pkt;
    unsigned int magic;

    if (len < 4 || p[0] != 'W' || p[1] != 'B')
        return WII_NOT;
    magic = be32(p);

    /* USB Loader GX (our fork) asks, by broadcast, where xerabora is, so
       the stub's address is set without typing it: "WBQ1", version. The
       answer says the port and the computer's name; the loader takes
       the address from where it came, or, where it cannot tell, from the
       last word: this computer's address on the way to the asker. */
    if (magic == M_WBQ1 && len >= 8) {
        unsigned char out[52];
        struct sockaddr_in me;
        socklen_t melen = sizeof(me);

        memset(out, 0, sizeof(out));
        memset(&me, 0, sizeof(me));
        getsockname(sock, (struct sockaddr *)&me, &melen);
        put32(out, M_WBR1);
        put32(out + 4, 1);
        put32(out + 8, ntohs(me.sin_port));
        if (gethostname((char *)out + 12, 35) != 0)
            snprintf((char *)out + 12, 36, "xerabora");
        out[47] = 0;
        {
            int s2 = (int)socket(AF_INET, SOCK_DGRAM, 0);   /* connected, never sent on: which address goes there */

            melen = sizeof(me);
            if (s2 >= 0) {
                if (connect(s2, (const struct sockaddr *)from, sizeof(*from)) == 0 &&
                    getsockname(s2, (struct sockaddr *)&me, &melen) == 0)
                    memcpy(out + 48, &me.sin_addr, 4);
#ifdef _WIN32
                closesocket(s2);
#else
                close(s2);
#endif
            }
        }
        if (sendto(sock, (const char *)out, sizeof(out), 0, (const struct sockaddr *)from, sizeof(*from)) < 0)
            log_warn("wii: USB Loader GX at %s asked where this PC is, but the answer could not be sent",
                     inet_ntoa(from->sin_addr));
        else
            log_info("wii: USB Loader GX at %s asked where this PC is; told it", inet_ntoa(from->sin_addr));
        return WII_HANDLED;
    }

    if (magic == M_WBK1 && len >= 168) {
        answer_disc(sock, from, p);
        return WII_HANDLED;
    }

    if (magic == M_WBG1 && len >= 16) {
        answer_list(sock, from, p, len);
        return WII_HANDLED;
    }

    if (magic == M_WBH1 && len >= 44) {
        unsigned int ver = be32(p + 4), have = be32(p + 24), where = be32(p + 28);
        unsigned int errors = be32(p + 32), off;
        unsigned char out[24 + PIECE];
        char id[7];
        int i, fresh = have == 0;
        const unsigned char *a_code = g_watch ? wii_watch : wii_agent;
        unsigned int a_len = g_watch ? wii_watch_len : wii_agent_len;
        unsigned int a_entry = g_watch ? wii_watch_entry : wii_agent_entry;

        for (i = 0; i < 6; i++)
            id[i] = (p[8 + i] >= 0x20 && p[8 + i] < 0x7F) ? (char)p[8 + i] : '?';
        id[6] = '\0';
        if (have == 0) {
            log_info("wii: stub %u in %s at %s: sending the %sagent, %u bytes, to %08X",
                     ver, id, inet_ntoa(from->sin_addr), g_watch ? "watching " : "", a_len, where);
            if (errors)
                log_info("wii: the stub had %u errors; the last: %d at step %u",
                         errors, (int)be32(p + 40), be32(p + 36));
            g.game[0] = '\0';
            set_game(id);
            g.hello = 1;
            g.pieces = 0;
        } else {
            g.pieces = 1;
        }
        if (g.agent_sum == 0)
            for (i = 0; i + 4 <= (int)a_len; i += 4)
                g.agent_sum += be32(a_code + i);
        off = have < a_len ? have : 0;
        put32(out, M_WBA1);
        put32(out + 4, a_len);
        put32(out + 8, off);
        put32(out + 12, a_len - off < PIECE ? a_len - off : PIECE);
        put32(out + 16, g.agent_sum);
        put32(out + 20, a_entry);
        memcpy(out + 24, a_code + off, be32(out + 12));
        send_to(sock, from, out, 24 + be32(out + 12));
        snprintf(serial, serial_size, "%s", g.game);
        return fresh ? WII_STARTED : WII_HANDLED;
    }

    if (magic == M_WBW1 && len >= 32) {
        if (be32(p + 8) != 0) {
            log_threads(p, len);
        } else if (len <= sizeof(g_samples[0].data)) {          /* it runs: keep the last ones */
            memmove(g_samples + 1, g_samples, sizeof(g_samples) - sizeof(g_samples[0]));
            memcpy(g_samples[0].data, p, len);
            g_samples[0].len = len;
            if (g.looked_at_end < 6 && strncmp(g.game, "SX4", 3) == 0 && g.game[3] != 'J') {
                if (g.looked_at_end++ < 3)                  /* a few times: it may get lost */
                    ask_memory(sock, from, XENO_INIT, XENO_INIT_LEN);
                else
                    ask_memory(sock, from, XENO_POOLS, XENO_POOLS_LEN);
            }
        }
        snprintf(serial, serial_size, "%s", g.game);
        return WII_TELEMETRY;
    }

    if (magic == M_WBX1 && len >= 43 * 4) {
        static const char *const kind[] = {"a reset", "a machine check", "a bad memory access", "a jump to a bad address",
                                           "an interrupt", "a misaligned access", "a bad instruction"};
        unsigned int type = be32(p + 8), i, n = (unsigned int)(len / 4);
        char line[300];
        size_t at = 0;

        if (g.crash_frame == be32(p + 4))
            return WII_HANDLED;                 /* it says so three times */
        g.crash_frame = be32(p + 4);
        log_warn("wii: %s crashed: %s at %08X (address %08X, DSISR %08X, SRR1 %08X), frame %u", g.game,
                 type < 7 ? kind[type] : "an exception", be32(p + 20), be32(p + 16), be32(p + 12), be32(p + 24),
                 g.crash_frame);
        log_info("wii:   LR %08X CTR %08X CR %08X exception %u", be32(p + 4 * (7 + 33)), be32(p + 4 * (7 + 34)),
                 be32(p + 4 * (7 + 32)), type);
        for (i = 0; i < 32; i += 8)
            log_info("wii:   r%-2u %08X %08X %08X %08X %08X %08X %08X %08X", i, be32(p + 4 * (7 + i)),
                     be32(p + 4 * (8 + i)), be32(p + 4 * (9 + i)), be32(p + 4 * (10 + i)), be32(p + 4 * (11 + i)),
                     be32(p + 4 * (12 + i)), be32(p + 4 * (13 + i)), be32(p + 4 * (14 + i)));
        line[0] = '\0';
        for (i = 43; i < n && at + 10 < sizeof(line); i++)
            at += (size_t)snprintf(line + at, sizeof(line) - at, " %08X", be32(p + 4 * i));
        log_info("wii:   called from%s", line);
        return WII_HANDLED;
    }

    if (magic == M_WBN1) {
        got_memory(p, len);
        return WII_HANDLED;
    }

    if (magic == M_WBB1 && len >= 44) {
        unsigned int ver = be32(p + 4), using = be32(p + 12), bad = be32(p + 24);

        if (need_game(sock, from))
            return WII_HANDLED;
        if (!g.said_running) {
            g.said_running = 1;
            /* It asked, and ran without waiting for the rest: the copy
               USB Loader GX RA put there is this one (stub.c, R_OWN). */
            log_info("wii: agent %u running in %s%s", ver, g.game,
                     g.hello && !g.pieces ? " (the one USB Loader GX brings)" : "");
            g.hello = 0;
        }
        if (len >= 68 && be32(p + 48) > g.reconnects) {
            static const char *const why[] = {"?", "a send never came back", "sends kept failing"};
            static const char *const step[] = {"", "closing the old socket", "a new socket", "the WiiConnect24 device",
                                               "starting WiiConnect24's sockets", "closing it", "the network device",
                                               "starting the network", "getting an address", "a new socket"};
            unsigned int w = be32(p + 60), f = be32(p + 56), frames = be32(p + 64);

            g.reconnects = be32(p + 48);
            log_warn("wii: the Wii lost its connection (%s; %u sends lost in all) and reconnected after %.1f s",
                     w < 3 ? why[w] : "?", be32(p + 44), frames / 60.0);
            if (f != 0)
                log_info("wii:   on the way a step failed: %s (%d)", f < 10 ? step[f] : "?", (int)be32(p + 52));
        }
        if (bad != 0 && bad == g.list_id && !g.list_refused) {
            g.list_refused = 1;
            log_warn("wii: the agent refused the watch list");
        }
        if (len >= 80 && be32(p + 68) == 2)
            found_by_agent(be32(p + 40), be32(p + 72), be32(p + 76));
        if (!use_game_ioctlv(sock, from, be32(p + 40), len >= 80 && be32(p + 68) == 1))
            offer_list(sock, from, using, be32(p + 16), be32(p + 20), list_ok);
        snprintf(serial, serial_size, "%s", g.game);
        return WII_TELEMETRY;
    }

    /* What changed since snapshot base: its blocks over the last one. */
    if ((magic == M_WBD1 || magic == M_WBS1) && len >= SNAP_HEAD && be32(p + 20) != 0) {
        memmove(g.pc + 1, g.pc, sizeof(g.pc) - sizeof(g.pc[0]));
        g.pc[0] = be32(p + 20);
    }
    if (magic == M_WBD1 && len >= SNAP_HEAD) {
        unsigned int seq = be32(p + 4), using = be32(p + 12), bytes = be32(p + 16);
        unsigned int n = be32(p + 28), base = be32(p + 32), i, at = SNAP_HEAD;
        int full;

        if (need_game(sock, from))
            return WII_HANDLED;
        snprintf(serial, serial_size, "%s", g.game);
        if (use_game_ioctlv(sock, from, be32(p + 24), 0))
            return WII_TELEMETRY;
        if (!list_ok || using != g.list_id || g.list_len == 0) {
            offer_list(sock, from, using, be32(p + 36), be32(p + 40), list_ok);
            return WII_TELEMETRY;
        }
        if (!g.have_last || base != g.last_seq || bytes != g.compact || bytes > SNAP_MAX)
            return WII_TELEMETRY;       /* lost track: wait for the next whole one */
        for (i = 0; i < n; i++) {
            unsigned int b, blen;

            if (at + 2 > len)
                return WII_TELEMETRY;
            b = (unsigned int)p[at] << 8 | p[at + 1];
            if (b * SNAP_BLK >= bytes)
                return WII_TELEMETRY;
            blen = bytes - b * SNAP_BLK < SNAP_BLK ? bytes - b * SNAP_BLK : SNAP_BLK;
            if (at + 2 + blen > len)
                return WII_TELEMETRY;
            memcpy(g.last + b * SNAP_BLK, p + at + 2, blen);
            at += 2 + blen;
        }
        g.last_seq = seq;
        full = expand(g.last, bytes);
        if (full <= 0 || !snapshot_feed_whole(seq, g.full, (unsigned int)full))
            return WII_TELEMETRY;
        return WII_SNAPSHOT;
    }

    if (magic == M_WBS1 && len >= SNAP_HEAD) {
        unsigned int seq = be32(p + 4), using = be32(p + 12), bytes = be32(p + 16);
        unsigned int off = be32(p + 28), part = be32(p + 32), k, need;
        int full;

        if (need_game(sock, from))
            return WII_HANDLED;
        snprintf(serial, serial_size, "%s", g.game);
        if (use_game_ioctlv(sock, from, be32(p + 24), 0))
            return WII_TELEMETRY;
        if (!list_ok || using != g.list_id || g.list_len == 0) {
            offer_list(sock, from, using, be32(p + 36), be32(p + 40), list_ok);
            return WII_TELEMETRY;
        }
        if (part > len - SNAP_HEAD || bytes > SNAP_MAX || off + part > bytes || off % SNAP_PART != 0)
            return WII_TELEMETRY;
        /* The parts of a snapshot, in any order; one lost loses it. */
        if (seq != g.snap_seq) {
            g.snap_seq = seq;
            g.snap_parts = 0;
        }
        k = off / SNAP_PART;
        memcpy(g.snap + off, p + SNAP_HEAD, part);
        g.snap_parts |= 1u << k;
        need = (bytes + SNAP_PART - 1) / SNAP_PART;
        if (g.snap_parts != (1u << need) - 1)
            return WII_TELEMETRY;
        g.snap_parts = 0;
        g.snap_seq = 0;
        memcpy(g.last, g.snap, bytes);
        g.last_seq = seq;
        g.have_last = 1;
        full = expand(g.snap, bytes);
        if (full <= 0 || !snapshot_feed_whole(seq, g.full, (unsigned int)full))
            return WII_TELEMETRY;
        if (!g.said_values) {
            g.said_values = 1;
            log_info("wii: values coming in, %u bytes a frame", bytes);
        }
        return WII_SNAPSHOT;
    }

    return WII_HANDLED; /* another WB packet: ours, echoed, or newer */
}
