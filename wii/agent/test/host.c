/* [new file] Runs the agent's own list check and snapshot code (agent.c, built for
   the Wii's CPU) under qemu-ppc, on a list and memory that
   wii/test/fake_wii.py dumped (DUMP=frame), and compares the snapshot
   with the one fake_wii.py worked out.
     make -C wii/agent host-test DIR=/tmp/dump */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define WB_HOST_TEST
#include "../agent.c"

static long load(const char *dir, const char *name, void *to, long max)
{
    char path[512];
    FILE *f;
    long n;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if ((f = fopen(path, "rb")) == NULL) { perror(path); exit(2); }
    n = (long)fread(to, 1, (size_t)max, f);
    fclose(f);
    return n;
}

/* A crash: a stand-in for the SDK's handler is hooked, "called" as the
   exception vector does, and must get every register back. */
u32 g_ctx[0x200 / 4], g_seen[4];
void sdk_handler(void); void sdk_rest(void); void do_crash(void);
__asm__(".text\nsdk_handler: stw 0,0(4)\nstw 1,4(4)\nstw 2,8(4)\nstmw 6,24(4)\n"
        "lis 5,g_seen@ha\naddi 5,5,g_seen@l\nstw 3,0(5)\nstw 4,4(5)\nstw 1,8(5)\nstw 20,12(5)\n"
        "lis 1,g_sp@ha\nlwz 1,g_sp@l(1)\nlmw 13,8(1)\nlwz 0,100(1)\nmtlr 0\naddi 1,1,96\nblr\n"
        "do_crash: mflr 0\nstw 0,4(1)\nstwu 1,-96(1)\nstmw 13,8(1)\nlis 5,g_sp@ha\nstw 1,g_sp@l(5)\n"
        "lis 20,0x1234\nori 20,20,0x5678\n"
        "li 3,2\nlis 4,g_ctx@ha\naddi 4,4,g_ctx@l\nb sdk_handler\n");
u32 g_sp;

static int crash_test(struct agent_vars *v)
{
    static u32 table[4];
    u32 *h = (u32 *)(REGION + R_TX), *stack = (u32 *)0x80700000;

    (void)table;
    *(u32 *)0x80003008 = 0x80600000;                /* the handler where a game's is */
    memcpy((void *)0x80600000, (void *)sdk_handler, 16);
    mprotect((void *)((u32)sdk_handler & ~0xFFFu), 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC);
    crash_hook(v);
    if (v->crash_back != 0x80600010) { printf("crash: NOT hooked\n"); return 1; }
    memcpy((void *)sdk_handler, (void *)0x80600000, 16);   /* run the stand-in's copy */
    __asm__ volatile("dcbst 0,%0; sync; icbi 0,%0; isync" : : "r"(sdk_handler));
    *(u32 *)CRASH_BACK_AT = (u32)sdk_handler + 16;
    stack[0] = 0x80700100; stack[0x40] = 0x80700200; stack[0x41] = 0x80111110; stack[0x80] = 0; stack[0x81] = 0x80222220;
    g_ctx[0x198 / 4] = 0x80123456;
    do_crash();
    printf("crash: report %08x type %u at %08x r20 %08x; handler got type %u, context %s, r20 %08x\n",
           h[0], h[2], h[5], h[7 + 20], g_seen[0], g_seen[1] == (u32)g_ctx ? "right" : "WRONG", g_seen[3]);
    return !(h[0] == M_WBX1 && h[2] == 2 && h[5] == 0x80123456 && h[27] == 0x12345678 && g_seen[0] == 2 &&
             g_seen[1] == (u32)g_ctx && g_seen[2] == g_ctx[1] && g_seen[3] == 0x12345678);
}

int main(int argc, char **argv)
{
    static u8 want[SNAP_MAX + 64], got_snap[SNAP_MAX];
    struct ctx c;
    struct agent_vars *v;
    long n, dn;
    u32 bytes, i, dp[MAX_DELTA];
    const char *dir = argc > 1 ? argv[1] : "/tmp";

    if (mmap((void *)0x80000000, 0x01800000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED ||
        mmap((void *)0x90000000, 0x03800000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    load(dir, "mem1.bin", (void *)0x80000000, 0x01800000);
    load(dir, "mem2.bin", (void *)0x90000000, REGION - 0x90000000);   /* not over our region */
    v = V;
    memset(v, 0, sizeof(*v));
    c.v = v;
    c.list = (u8 *)(v + 1);
    c.slots = (u8 *)(REGION + R_SLOTS);
    n = load(dir, "list.bin", c.list, LIST_MAX);
    v->got = (u32)n;
    bytes = check_list(&c);
    printf("list %ld bytes, %u entries, %u nodes: %s, %u bytes a frame; its workspace ends %ld bytes into %u\n", n,
           v->entries, v->nodes, bytes ? "accepted" : "REFUSED", bytes,
           bytes ? (long)((u8 *)(v->offs + v->entries) - c.list) : 0L, (unsigned)LIST_MAX);
    if (!bytes)
        return 1;
    dn = load(dir, "dprev.bin", dp, sizeof(dp)) / 4;
    for (i = 0; i < (u32)dn; i++) v->delta_prev[i] = dp[i];
    take(&c);
    for (i = 0; i < bytes; i++) got_snap[i] = *snap_at(&c, i);
    n = load(dir, "snap.bin", want, sizeof(want));
    if (n != (long)bytes || memcmp(want, got_snap, bytes) != 0) {
        for (i = 0; i < bytes && want[i] == got_snap[i]; i++) {}
        printf("DIFFERENT: fake_wii.py %ld bytes, agent %u; first difference at byte %u\n", n, bytes, i);
        return 1;
    }
    printf("snapshot identical to fake_wii.py's (%u bytes)\n", bytes);
    if (mmap((void *)0xCD000000, 0x1000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED) {
        perror("mmap");
        return 2;
    }
    {
        static struct wb_stub st;
        static struct wb_cfg cf;
        st.cfg = (u32)&cf;
        v->st = &st;
        if (crash_test(v))
            return 1;
    }

    /* the search for IOS_IoctlvAsync: fake_wii.py's stand-in function, or
       wherever argv[2] says, with some link-time bits changed */
    if (argc > 2) {
        u32 at = (u32)strtoul(argv[2], 0, 16), k, frames = 0, *rx;
        c.rx = (u8 *)(REGION + R_RX);
        rx = (u32 *)c.rx;
        *(u32 *)(at + 8) = 0x48001235;               /* bl somewhere */
        *(u32 *)(at + 12) = 0x3C608055;              /* lis r3, an address */
        rx[0] = M_WBI1; rx[1] = 0x80004000; rx[2] = 0x80800000; rx[3] = 57;
        for (k = 0; k < 57; k++) rx[4 + k] = insn_mask(((u32 *)at)[k]);
        *(u32 *)(at + 8) = 0x4BFF0001;               /* linked elsewhere */
        *(u32 *)(at + 12) = 0x3C608012;
        v->list_id = 0; v->ioctlv = 0; v->scan = 0;
        got_packet(&c, 16 + 57 * 4);
        if (v->scan != 1) { printf("search NOT started\n"); return 1; }
        while (v->scan == 1) { scan_step(&c); frames++; }
        printf("search: %08x after %u frames, %u of 57 (wanted %08x)\n", v->ioctlv, frames, v->scan_best, at);
        if (v->ioctlv != at) return 1;
        *(u32 *)at = 0; for (k = 0; k < 20; k++) ((u32 *)at)[k] = 0;
        v->ioctlv = 0; v->scan = 0; rx[0] = M_WBI1;
        got_packet(&c, 16 + 57 * 4);
        for (frames = 0; v->scan == 1; frames++) scan_step(&c);
        printf("not there: %08x after %u frames\n", v->ioctlv, frames);
        if (v->ioctlv) return 1;
    }
    return 0;
}
