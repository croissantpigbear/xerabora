/*
  The watch list: which addresses the console reads every frame, in
  which order, and the sparse memory image built from its snapshots.
*/
#ifndef XERABORA_WATCHLIST_H
#define XERABORA_WATCHLIST_H

#include <stddef.h>
#include <stdint.h>

#include "rc_client.h"
#include "rc_runtime_types.h"

/* Builds the list from the memrefs of the game loaded in rc_client.
   Returns 1 on success. */
int watchlist_build(rc_client_t *client);

int watchlist_count(void);
/* Achievements reading through a pointer chain the console cannot be
   asked to follow: active, but they cannot unlock. Reported as
   "unsupported". Chains that compiled into nodes are not counted. */
int watchlist_indirect_count(void);
/* Pointer chains the console resolves every frame. */
int watchlist_node_count(void);
/* Direct values in a snapshot. */
int watchlist_bytes(void);
/* Direct values plus one (address, value) pair per node: what a console
   that follows pointers sends. Equal to watchlist_bytes() when the set
   has no chains. */
int watchlist_snapshot_bytes(void);

/* What the loaded set would need with no ceiling at all, and what the
   still-locked achievements and the leaderboards alone would need. The
   numbers decide whether the ceilings move or the wire has to change. */
struct watch_survey
{
    int achievements, locked, leaderboards;
    /* Every memref in the pool: direct reads, their bytes, pointer
       chains, chains the console could follow, snapshot bytes. */
    int entries, bytes, chains, chains_ok, snapshot;
    /* The same five numbers for what locked achievements and
       leaderboards read. */
    int need_entries, need_bytes, need_chains, need_chains_ok, need_snapshot;
    /* Direct addresses the console reads as zero: the scratchpad,
       which RA maps at 0x02000000, and kernel RAM below 0x80000; and
       the achievements that read one of them. */
    int scratch, low, scratch_ach, low_ach;
};
void watchlist_survey(rc_client_t *client, struct watch_survey *out);
/* Why the last watchlist_build failed, one short sentence the console
   can print: "" after a build that succeeded. */
const char *watchlist_last_error(void);
/* The survey as three log lines. */
void watchlist_log_survey(rc_client_t *client);

/* Serialises the list in the on-wire/file format the console expects.
   Returns the number of bytes written, 0 if it does not fit. */
int watchlist_serialize(unsigned char *out, size_t cap, const char *hash);

/* Snapshot values, in list order. */
unsigned char *watchlist_values(void);
void watchlist_set_have_values(int have);
/* Whether the last snapshot carried the node pairs. An older console
   sends direct values only. */
void watchlist_set_have_nodes(int have);

int watchlist_have_nodes(void);

/* [WII] Before a frame: what rcheevos takes for "before it last changed" is
   made what the console has (Wii), where a list follows pointers from it. */
void watchlist_match_priors(void);

/* [WII] What the Wii agent has room for (wii/agent/agent.c). In WII_AGENT_ROOM
   bytes (LIST_MAX): the list, then a word per node and two bytes per
   address. A snapshot takes 8 packets of 1428 bytes at most. */
#define WII_AGENT_ROOM    38048
#define WII_AGENT_SNAP    11424
#define WII_AGENT_ENTRIES 8192
#define WII_AGENT_NODES   4096
#define WII_AGENT_NEEDS(list, nodes, entries) ((((long)(list) + 3) & ~3L) + 4L * (nodes) + 2L * (entries))

/* Where a memref's value sits in a snapshot: the entry index, or the
   node index with *is_node set. -1 when the console does not read it. */
int watchlist_locate(const rc_memref_t *m, int *is_node);
void watchlist_entry_info(int i, unsigned int *address, unsigned int *size, unsigned int *offset);

/* rc_client memory callback backed by the last snapshot. */
uint32_t watchlist_read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes,
                               rc_client_t *client);

/* [WII] The rest of this file. The list for a Wii agent, big-endian (see watchlist.c). Returns the
   bytes written, 0 when it does not fit. */
int watchlist_serialize_wii(unsigned char *out, size_t cap);
/* 1 when the loaded game's console reads memory big-endian. */
int watchlist_is_be(void);

/* The size of the buffer watchlist_values() returns. */
int watchlist_values_cap(void);

/* The achievements the last build cannot read, and the reason for each
   (static strings). Returns how many; fills at most max. */
int watchlist_unreadable(unsigned *ids, const char **why, int max);
/* [PS2] Achievements that work because the achievements' chains went first. */
int watchlist_ps2_gained(void);

/* [PS2] What the console can do, for the next build. It says so in "RAQ1". */
#define PS2_LEVEL_OLD    0      /* RA_NODE_MAX_OLD chains: hacan359's OPL, or ours before 22.12.2026 */
#define PS2_LEVEL_CHAINS 1      /* RA_NODE_MAX of them */
#define PS2_LEVEL_OPS    2      /* and operation nodes: two memory values combined, divided... */
void watchlist_set_ps2_level(int level);
int watchlist_ps2_level(void);
/* Bytes a Wii agent sends a frame for the last build: entries' values,
   then each node's value. */
int watchlist_compact_bytes(void);
/* The chain step (an rc_memref_t) that stops unreadable achievement i. */
const void *watchlist_unreadable_memref(int i);

#endif
