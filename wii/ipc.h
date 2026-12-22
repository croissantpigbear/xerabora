/* [new file] Our own IOS requests, sent straight through the IPC mailbox, so that
   no game function is needed and the same code runs in any game.

   The game's IPC interrupt handler (the same in every game: it is the
   SDK's) still takes the reply. For a request whose callback is null it
   only invalidates the buffers and wakes the request's thread queue; a
   zeroed queue has nobody to wake, and nothing is freed (Petari:
   ipcclt.c, IpcReplyHandler). So each request is 32 bytes for IOS and
   64 zero bytes after it where the SDK keeps the callback and the queue.
   We watch the request itself to see that IOS answered.

   The mailbox (Hollywood IPC registers):
     0xCD000000 PPCMSG   the request's physical address
     0xCD000004 PPCCTRL  bit 0 X1: a message is waiting for IOS
                         bit 1 Y2: IOS took one (write 1 to clear)
                         bit 2 Y1: IOS replied (write 1 to clear)
                         bits 4, 5: interrupt enables, kept as they are
   A message goes out only when the mailbox is empty, with interrupts
   off, and we wait for IOS to take it before letting the game run, so
   the game's own sender never finds our message in the way. The ack
   IOS raises for it reaches the game's ack handler, which caps its
   count at one: nothing to undo. */
#ifndef WB_IPC_H
#define WB_IPC_H

#include "wiira.h"

#define IOS_OPEN   1
#define IOS_CLOSE  2
#define IOS_IOCTL  6
#define IOS_IOCTLV 7

#define REQ_PENDING 0x7EEDBEEF    /* in .result until IOS answers */

struct ios_req {                  /* 96 bytes, 32-byte aligned */
    u32 cmd;
    s32 result;
    s32 fd;
    u32 args[5];
    u32 sdk[16];                  /* the SDK's callback, queue...: zero */
};

static inline u32 phys(const void *p) { return p ? ((u32)p & 0x3FFFFFFF) : 0; }

static __attribute__((unused, noinline)) void dc_flush(const void *p, u32 n)
{
    u32 a = (u32)p & ~31u, end = (u32)p + n;
    for (; a < end; a += 32) __asm__ volatile("dcbf 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static __attribute__((unused, noinline)) void dc_invalidate(const void *p, u32 n)
{
    u32 a = (u32)p & ~31u, end = (u32)p + n;
#ifndef WB_HOST_TEST            /* dcbi is not for user programs (qemu-ppc) */
    for (; a < end; a += 32) __asm__ volatile("dcbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync" : : : "memory");
#else
    (void)a; (void)end;
#endif
}

static inline void ic_invalidate(const void *p, u32 n)
{
    u32 a = (u32)p & ~31u, end = (u32)p + n;
    for (; a < end; a += 32) __asm__ volatile("dcbst 0,%0; sync; icbi 0,%0" : : "r"(a) : "memory");
    __asm__ volatile("sync; isync" : : : "memory");
}

#define IPC_MSG  (*(volatile u32 *)0xCD000000)
#define IPC_CTRL (*(volatile u32 *)0xCD000004)

/* Sends r. 0: on its way; 1: the mailbox is busy, try next frame;
   -1: IOS did not take it in time (it may still). */
static __attribute__((unused, noinline)) s32 ipc_send(struct ios_req *r)
{
    u32 msr, i;
    s32 rc = 1;

    r->result = REQ_PENDING;
    dc_flush(r, sizeof(*r));
#ifndef WB_HOST_TEST
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    __asm__ volatile("mtmsr %0" : : "r"(msr & ~0x8000u));    /* interrupts off */
#endif
    if (!(IPC_CTRL & 1)) {
        IPC_MSG = phys(r);
        IPC_CTRL = (IPC_CTRL & 0x30) | 1;
        rc = -1;
        for (i = 0; i < 200000; i++)
            if (!(IPC_CTRL & 1)) {
                rc = 0;
                break;
            }
    }
#ifndef WB_HOST_TEST
    __asm__ volatile("mtmsr %0" : : "r"(msr));
#else
    (void)msr;
#endif
    return rc;
}

/* Has IOS answered r? Its result is in r->result then. */
static __attribute__((unused, noinline)) int ipc_done(struct ios_req *r)
{
    dc_invalidate(r, 32);
    return r->result != (s32)REQ_PENDING;
}

static __attribute__((unused, noinline)) void ipc_clear(struct ios_req *r)
{
    u32 i;
    for (i = 0; i < sizeof(*r) / 4; i++) ((u32 *)r)[i] = 0;
}

static __attribute__((unused, noinline)) s32 ipc_open(struct ios_req *r, const char *path, u32 mode)
{
    u32 n = 0;
    while (path[n]) n++;
    dc_flush(path, n + 1);
    ipc_clear(r);
    r->cmd = IOS_OPEN;
    r->args[0] = phys(path);
    r->args[1] = mode;
    return ipc_send(r);
}

static __attribute__((unused, noinline)) s32 ipc_close(struct ios_req *r, s32 fd)
{
    ipc_clear(r);
    r->cmd = IOS_CLOSE;
    r->fd = fd;
    return ipc_send(r);
}

static __attribute__((unused, noinline)) s32 ipc_ioctl(struct ios_req *r, s32 fd, u32 n, void *in, u32 inlen, void *out, u32 outlen)
{
    if (in) dc_flush(in, inlen);
    if (out) dc_flush(out, outlen);
    ipc_clear(r);
    r->cmd = IOS_IOCTL;
    r->fd = fd;
    r->args[0] = n;
    r->args[1] = phys(in);
    r->args[2] = inlen;
    r->args[3] = phys(out);
    r->args[4] = outlen;
    return ipc_send(r);
}

/* vec: nin + nio entries with virtual addresses; turned into physical
   ones here (the game's reply handler turns them back). */
static __attribute__((unused, noinline)) s32 ipc_ioctlv(struct ios_req *r, s32 fd, u32 n, u32 nin, u32 nio, iovec *vec)
{
    u32 i;
    for (i = 0; i < nin + nio; i++) {
        if (vec[i].base) dc_flush(vec[i].base, vec[i].len);
        vec[i].base = (void *)phys(vec[i].base);
    }
    dc_flush(vec, (nin + nio) * sizeof(iovec));
    ipc_clear(r);
    r->cmd = IOS_IOCTLV;
    r->fd = fd;
    r->args[0] = n;
    r->args[1] = nin;
    r->args[2] = nio;
    r->args[3] = phys(vec);
    return ipc_send(r);
}

#endif
