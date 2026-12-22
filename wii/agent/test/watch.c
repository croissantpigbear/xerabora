/* [new file] The watching agent's report, under qemu-ppc, with made-up threads.
     make -C wii/agent watch-test   (writes /tmp/watch.bin) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#define WB_HOST_TEST
#include "../agent.c"

static int g_called;
static void game_vi(s32 intr, void *ctx) { g_called += intr == 24 && ctx == (void *)0x80001234; }

int main(void)
{
    static struct wb_stub st;
    static struct wb_cfg cf;
    struct agent_vars *v = V;
    u32 *a = (u32 *)0x80700000, *b = (u32 *)0x80701000, *sp = (u32 *)0x80702000, i;
    FILE *f;
    pid_t ios;

    mmap((void *)0x80000000, 0x01800000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mmap((void *)0x90000000, 0x03800000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mmap((void *)0xCD000000, 0x1000, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    memset(v, 0, sizeof(*v));
    st.cfg = (u32)&cf;
    v->st = &st;
    v->crash_back2 = (u32)game_vi;
    v->frame = 600;
    *(u32 *)0x800000DC = (u32)a;
    a[0x2C8 / 4] = 4 << 16; a[0x2D0 / 4] = 16; a[0x198 / 4] = 0x80361234; a[0x84 / 4] = 0x80365678;
    a[0x2DC / 4] = 0x80600010; a[0x2FC / 4] = (u32)b; a[0x308 / 4] = 0x80703000; *(u32 *)0x80703000 = 0xDEADBABE; a[1] = (u32)sp;
    sp[0] = (u32)(sp + 8); sp[8] = (u32)(sp + 16); sp[9] = 0x80111111; sp[17] = 0x80222222;
    b[0x2C8 / 4] = 2 << 16; b[0x2D0 / 4] = 31; b[0x198 / 4] = 0x80399999;
    for (i = 0; i < 300; i++) watch_retrace(24, (void *)0x80001234);   /* IOS takes nothing */
    printf("watch: IOS stopped: %u reports taken\n", v->reports);
    if (v->reports) return 1;
    v->quiet = 0;
    if ((ios = fork()) == 0)
        for (;;) *(volatile u32 *)0xCD000004 = 0;      /* IOS takes each message */
    usleep(200000);
    for (i = 0; i < 400; i++) watch_retrace(24, (void *)0x80001234);
    kill(ios, SIGKILL);
    printf("ios pid %d, mailbox %08x, last result %08x\n", (int)ios, IPC_CTRL, v->send_req.result);
    printf("watch: game's handler called %d of 700, %u reports\n", g_called, v->reports);
    f = fopen("/tmp/watch.bin", "wb");
    fwrite((void *)(REGION + R_TX), 1, 32 + 2 * 64, f);
    fclose(f);
    return !(g_called == 700 && v->reports == 4);
}
