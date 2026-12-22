/* [new file] Runs the stub's own got_packet() (stub.c, built for the Wii's CPU) under
   qemu-ppc: which agent ends up running, and from where.
     make -C wii/stub host-test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define WB_HOST_TEST
#include "../stub.c"

char stub_end[] __attribute__((aligned(8))) = "";
static u8 agent_file[AGENT_MAX], other[AGENT_MAX];
static struct wb_stub st;

static u32 sum_of(const u8 *a, u32 n)
{
    u32 i, sum = 0;
    for (i = 0; i < n / 4; i++) sum += ((const u32 *)a)[i];
    return sum;
}

/* What USB Loader GX RA does before the game starts. */
static void own_copy(const u8 *a, u32 n, u32 entry)
{
    u32 *own = (u32 *)(REGION + R_OWN);
    memcpy((void *)(REGION + R_AGENT), a, n);
    own[0] = M_WBA1; own[1] = n; own[2] = 0; own[3] = n; own[4] = sum_of(a, n); own[5] = entry;
}

/* The PC's side: answers hellos until the stub has an agent. Returns how
   many pieces it took. */
static int serve(const u8 *a, u32 n, u32 entry)
{
    int k;
    for (k = 1; k < 50; k++) {
        u32 *p = (u32 *)(REGION + R_RX), off = st.have < n ? st.have : 0, len = n - off < 1400 ? n - off : 1400;
        p[0] = M_WBA1; p[1] = n; p[2] = off; p[3] = len; p[4] = sum_of(a, n); p[5] = entry;
        memcpy(p + 6, a + off, len);
        got_packet(&st, 24 + len);
        if (st.loaded) return k;
    }
    return -1;
}

static void fresh(void)
{
    memset((void *)REGION, 0, REGION_SIZE);
    memset(&st, 0, sizeof(st));
    st.region = REGION;
}

static int bad;
static void want(const char *what, int ok) { printf("%-52s %s\n", what, ok ? "ok" : "WRONG"); bad += !ok; }
static int holds(const u8 *a, u32 n, u32 entry)
{
    return !memcmp((void *)(REGION + R_AGENT), a, n) && st.entry == REGION + R_AGENT + entry;
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "", "rb");
    u32 n, all;
    int k;

    if (!f || mmap((void *)REGION, REGION_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED)
        return 2;
    n = (u32)fread(agent_file, 1, sizeof(agent_file), f);
    memcpy(other, agent_file, n);
    other[100] ^= 1;
    all = (n + 1399) / 1400;

    fresh();
    k = serve(agent_file, n, 0xE64);
    want("no copy: the PC's, piece by piece", k == (int)all && holds(agent_file, n, 0xE64));
    fresh(); own_copy(agent_file, n, 0xE64);
    k = serve(agent_file, n, 0xE64);
    want("the loader's copy: runs after one packet", k == 1 && holds(agent_file, n, 0xE64));
    fresh(); own_copy(agent_file, n, 0xE64);
    {   /* a PC that says the right sum but sends other code and another entry */
        u32 *p = (u32 *)(REGION + R_RX);
        p[0] = M_WBA1; p[1] = n; p[2] = 0; p[3] = 1400; p[4] = sum_of(agent_file, n); p[5] = 0x40;
        memset(p + 6, 0xEE, 1400);
        got_packet(&st, 24 + 1400);
    }
    want("nothing of the PC's is taken then", st.loaded && holds(agent_file, n, 0xE64));
    fresh(); own_copy(agent_file, n, 0xE64); ((u8 *)(REGION + R_AGENT))[4000] ^= 0x10;
    k = serve(agent_file, n, 0xE64);
    want("a spoilt copy: the PC's is loaded", k == (int)all + 1 && holds(agent_file, n, 0xE64));
    fresh(); own_copy(agent_file, n, 0xE64);
    k = serve(other, n, 0x40);
    want("another version on the PC: that one is loaded", k == (int)all && holds(other, n, 0x40));
    return bad != 0;
}
