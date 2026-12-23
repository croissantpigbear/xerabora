/*
  [new file] [PS2] The part of OPL's src/ranet.c that asks for "RA 12/76", on this
  computer: counts.py cuts it out of the file and includes it here. What it
  calls is below. Usage: counts CLIENT_PORT SERIAL...; prints what the menu
  would show and how long that took.
*/
#include <arpa/inet.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define LOG(...) fprintf(stderr, __VA_ARGS__)
#define disconnect close
#define IO_OK 0
#define IO_CUSTOM_SIMPLEACTION 1

static char g_rx[2048];
static int g_port, g_lock_io;
static void (*g_job)(void);
static u32 pad_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static void pad_hold(void) {}
static void pad_release(void) {}
static int ioPutRequest(int t, void *f) { (void)t; g_job = (void (*)(void))f; return g_lock_io; }
static int pc_targets(struct sockaddr_in to[2])
{
    memset(to, 0, 2 * sizeof(to[0]));
    to[0].sin_family = AF_INET; to[0].sin_port = htons(g_port); to[0].sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return 1;
}
static int open_pc_socket(char *a, int sz, u8 ip[4])
{
    struct sockaddr_in me = {.sin_family = AF_INET}; socklen_t n = sizeof(me); int s = socket(AF_INET, SOCK_DGRAM, 0);
    (void)ip; me.sin_addr.s_addr = htonl(INADDR_LOOPBACK); bind(s, (struct sockaddr *)&me, sizeof(me)); getsockname(s, (struct sockaddr *)&me, &n);
    snprintf(a, sz, " 127.0.0.1 %d", ntohs(me.sin_port));
    return s;
}
static int ask(int s, struct sockaddr_in *to, int *nto, const char *req, char *out, int max, int tries)
{
    int t, w, n;
    (void)nto;
    if (max > 993) max = 993;           /* RA_RECV_MAX */
    for (t = 0; t < tries; t++) {
        while (recv(s, out, max - 1, MSG_DONTWAIT) > 0) ;
        sendto(s, req, strlen(req), 0, (struct sockaddr *)to, sizeof(*to));
        for (w = 0; w < 10; w++) {
            if ((n = recv(s, out, max - 1, MSG_DONTWAIT)) > 0) { out[n] = 0; return n; }
            usleep(25000);
        }
    }
    return -1;
}
#include "counts_opl.inc"

int main(int argc, char **argv)
{
    char text[24];
    u32 start = pad_ms();
    int i, jobs = 0;

    g_port = atoi(argv[1]);
    while (g_counts_n == 0 && pad_ms() - start < 25000) {       /* the menu draws */
        raCountText(argv[2], text, sizeof(text));
        if (g_job) { void (*j)(void) = g_job; g_job = NULL; jobs++; j(); }
        usleep(16000);
    }
    printf("%d games after %.1f s, asked %d times\n", g_counts_n, (pad_ms() - start) / 1000.0, jobs);
    for (i = 2; i < argc; i++)
        printf("%s %s\n", argv[i], raCountText(argv[i], text, sizeof(text)) ? text : "-");
    return 0;
}
