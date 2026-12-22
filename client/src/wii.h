/*
  [WII] New in this fork: the Wii as a console.

  A small piece of code (the stub) that USB Loader GX RA starts games
  with runs once a frame and fetches the agent (wii/agent, built in here
  as wii_data.c) from this client, and the agent streams the watch
  list's values. Packets start with "WB"; everything else is left to
  console.c. The protocol is written down in protocol/WII.md.

    WBH1  stub -> PC   hello: version, game ID, how much agent it has
    WBA1  PC -> stub   a piece of the agent
    WBB1  agent -> PC  heartbeat without a list
    WBL1  PC -> agent  a piece of the watch list
    WBS1  agent -> PC  one frame's snapshot
    WBF1  PC -> agent  where the game's IOS_IoctlvAsync is
    WBM1  PC -> agent  read memory; WBN1 is the answer

  The Wii always speaks first and the answer goes back to where it came
  from, so a router between the two is no problem.
*/
#ifndef XERABORA_WII_H
#define XERABORA_WII_H

#include <stddef.h>

#include "platform.h"
#include "rc_client.h"

/* The port a Wii sends to: USB Loader GX RA has it built in. */
#define WII_DEFAULT_PORT 46464

#define WII_NOT       0 /* not a Wii packet */
#define WII_HANDLED   1 /* nothing more to do */
#define WII_STARTED   2 /* the stub is in a game that has just started */
#define WII_TELEMETRY 3 /* the agent runs the named game; no snapshot */
#define WII_SNAPSHOT  4 /* and a complete snapshot is in watchlist_values() */

/* Loads what earlier runs found out about games (wii file in the config
   directory). */
void wii_init(void);

/* Handles a packet if it is a Wii one. list_ok: a set for the running
   game is loaded and no worker is rebuilding the watch list, so it may
   be read and sent. On WII_STARTED, WII_TELEMETRY and WII_SNAPSHOT the
   game ID is in serial. */
int wii_serve(sock_t sock, const char *pkt, size_t len, const struct sockaddr_in *from,
              int list_ok, char *serial, size_t serial_size);

/* Forget the list sent to the agent: the set changed. */
void wii_forget_list(void);

/* --wii-watch: for a game that gets stuck. */
void wii_watch_agent(void);

/* The console went silent: where the game was, for the log. */
void wii_link_lost(void);

#endif
