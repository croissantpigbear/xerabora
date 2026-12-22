/* [new file] wiira on the Wii: what the stub (a Gecko C0 code) and the agent (sent
   by the PC, run by the stub) share. Nothing here belongs to one game. */
#ifndef WIIRA_H
#define WIIRA_H

typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef unsigned char u8;

typedef struct { void *base; u32 len; } iovec;

/* /dev/net/kd/request and /dev/net/ip/top, numbered as libogc has them */
#define KD_STARTUP_SOCKET 6
#define SO_RECVFROM       12
#define SO_SENDTO         13
#define SO_SOCKET         15
#define SO_GETHOSTID      16
#define SO_STARTUP        31
#define AF_INET           2
#define SOCK_DGRAM        2

/* The disc slot light: on the Broadway's own GPIO bank (libogc wiilight). */
#define GPIO_OUT          0xCD0000C0
#define SLOT_LED          0x20

/* Our memory: the last 64 KB of the game's MEM2 arena, 0x935D0000 to
   0x935E0000, just below the IPC buffer. USB Loader GX lowers the
   arena's end before the game starts (the word at 0x80003128, and in
   games that have it fixed in their code, there), so OSInit leaves this alone.

   It is the top, not the bottom, so that everything the game puts in
   MEM2 keeps the address it has on Dolphin: some achievement sets
   compare against absolute MEM2 addresses (Super Mario Galaxy's "The
   Yellow Brick Road" looks for its panels' name strings at 0x91EE51E9),
   and taking the arena's first 64 KB moved them all. The SDK maps the
   top of MEM2 for code with IBAT7 in the 56 MB layout; the stub maps
   this block with IBAT5 if no IBAT covers it. The stub checks that the
   arena ends 64 KB earlier than it would. */
#define MEM2_HI           0x80003128
#define REGION            0x935D0000
#define REGION_SIZE       0x10000

/* Inside the region: */
#define R_STUB_REQ        0x0000    /* 2 IOS requests, 96 bytes each */
#define R_PATH_KD         0x00C0
#define R_PATH_TOP        0x00E0
#define R_IO              0x0100
#define R_SEND_PARAMS     0x0120
#define R_SEND_VEC        0x0160
#define R_RECV_PARAMS     0x0180
#define R_RECV_VEC        0x01A0
#define R_HELLO           0x01C0
#define R_RX              0x0400    /* receive buffer, the stub's then the agent's */
#define RX_MAX            1536
#define R_TX              0x0A00    /* the agent's send buffer */
#define TX_MAX            1472
#define R_OWN             0x0FC0    /* what the loader put there itself: as a WBA1 packet's head */
#define R_AGENT           0x1000    /* the agent's code */
#define AGENT_MAX         0x2000
#define R_AGENT_DATA      0x3000    /* the agent's variables, to the end */

#define WB_VERSION        4

/* Packets (UDP, big-endian; the Wii always speaks first, the PC answers
   to where the packet came from):
     Wii -> PC  WBH1  stub hello: asks for the agent, from byte `have`;
                      says where it goes
     PC -> Wii  WBA1  a piece of the agent, relocated for that address
     Wii -> PC  WBB1  agent heartbeat (no watch list yet)
     PC -> Wii  WBL1  a piece of the watch list
     Wii -> PC  WBS1  a frame's values */
#define M_WBH1 0x57424831
#define M_WBA1 0x57424131
#define M_WBB1 0x57424231
#define M_WBL1 0x57424C31
#define M_WBS1 0x57425331
#define M_WBD1 0x57424431   /* Wii -> PC: what changed since the last snapshot */
#define M_WBF1 0x57424631   /* PC -> Wii: the game's IOS_IoctlvAsync */
#define M_WBI1 0x57424931   /* PC -> Wii: find IOS_IoctlvAsync yourself: from, to, words, the fingerprint */
#define M_WBX1 0x57425831   /* Wii -> PC: the game crashed: where, and the registers */
#define M_WBW1 0x57425731   /* Wii -> PC: the game got stuck: its threads (the watching agent) */
#define M_WBM1 0x57424D31   /* PC -> Wii: read memory */
#define M_WBN1 0x57424E31   /* Wii -> PC: the memory */

struct wb_cfg {
    u32 magic;            /* "WBCF" */
    u32 pc_ip;
    u32 pc_port;
    char paths[36];       /* "/dev/net/kd/request", "/dev/net/ip/top": copied to the region */
};

/* What the stub hands the agent. */
struct wb_stub {
    u32 ready;            /* "WBST" once set up */
    u32 frame;
    u32 phase;
    u32 busy;             /* a setup or send request is out */
    u32 rx_busy;          /* a receive is out */
    s32 result;
    s32 kd, top, sock;
    u32 ip;
    u32 wait, want;
    u32 errors, err_phase;
    s32 err;
    u32 have;             /* agent bytes received */
    u32 loaded;
    u32 entry;
    u32 region;           /* our 64 KB */
    u32 cfg;              /* address of the wb_cfg */
};

typedef void (*wb_agent_entry)(struct wb_stub *st);

#endif
