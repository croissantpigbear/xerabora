# Wire protocol: the Wii

*New in this fork.* The PS2's protocol is in [`PROTOCOL.md`](PROTOCOL.md).
The Wii's is its own, for three reasons:

- the agent is not installed on the console: the client sends it, so a
  fix to it needs no new file on the SD card;
- the Wii is behind whatever router the player has, so it always speaks
  first and the answer goes back to where the packet came from;
- the list and the snapshot are smaller, because the agent has 64 KB for
  everything and the Wii's network shares a processor with its disc and
  USB reads.

The meaning is the same: the client loads the set, builds the watch list,
and feeds each snapshot to rcheevos.

UDP, port 46464. Every number is a 32-bit big-endian word. A packet
starts with four letters.

## In the loader

| packet | from | words after the letters |
|---|---|---|
| `WBQ1` | Wii | version. Broadcast, or to each address of the network: where is the client? |
| `WBR1` | PC | version, port, the computer's name (36 bytes), the computer's address (0: take the packet's source) |
| `WBG1` | Wii | version, batch, count (16 at most), then per game its ID (8 bytes) and two names (60 bytes each) |
| `WBP1` | PC | version, batch, state, count, then per game RetroAchievements has: ID (8 bytes), RA's number, unlocked, achievements, RA's title (60 bytes). State 0: asking RA, wait; 1: here; 2: no Web API key; 3: RA did not answer |

## A game starts

The loader puts a stub ([`wii/stub`](../wii/stub), a Gecko C0 code) in the
game. It runs once a frame, waits ten seconds, brings up the network, and:

| packet | from | words |
|---|---|---|
| `WBH1` | Wii | version, game ID (12 bytes), ..., bytes of the agent it has, where it goes, errors |
| `WBA1` | PC | agent's length, this piece's offset and length, checksum, entry, the piece (1024 bytes at most) |

A `WBH1` with no bytes yet means a game has just started. With the whole
agent and a right checksum the stub calls it every frame from then on.

## The agent runs

| packet | from | words |
|---|---|---|
| `WBB1` | Wii | heartbeat while there is no list: version, frame, list in use, list being received and its bytes so far, the last list refused, then counters |
| `WBF1` | PC | where the game's own `IOS_IoctlvAsync` is |
| `WBI1` | PC | look for it: from, to, count, the function's instructions with what linking changes masked out |
| `WBM1` | PC | read memory: address, length |
| `WBN1` | Wii | the answer: address, length, bytes |
| `WBL1` | PC | a piece of the watch list: list ID, whole length, offset, length, bytes |
| `WBS1` | Wii | a snapshot, or a part of it: sequence, frame, list ID, whole length, where the game's thread is, `IOS_IoctlvAsync`, this part's offset and length, list being received and its bytes; then the values |
| `WBD1` | Wii | what changed since the snapshot before: the same header with the number of blocks and the sequence it follows in place of offset and length; then per block its index (16 bits) and its 28 bytes |
| `WBX1` | Wii | the game crashed: frame, exception, DSISR, DAR, SRR0, SRR1, registers, the callers |
| `WBW1` | Wii | the game's threads (`--wii-watch`) |

The agent begins with IOS requests of its own. Some games do not bear
those every frame, so the client finds the game's `IOS_IoctlvAsync` and
the agent sends through that.

USB Loader GX RA also brings the agent (`wii/for-loader.sh` hands it over): it
puts it at 0x935D1000 before the game starts, with a `WBA1` head at 0x935D0FC0.
The stub still asks. When the client's first `WBA1` names the same length and
sum, the stub runs the loader's copy from the loader's entry and takes nothing
of the client's; otherwise the client's is loaded as before.

The client remembers where it was in each game. Two revisions of a disc have
one ID and the function in different places, so before using a remembered
address it reads what is there and compares it; if it is something else, the
agent looks again.

A snapshot of up to 8 packets of 1428 bytes goes whole every half second;
in between only `WBD1`. A `WBD1` that does not follow the last snapshot
the client has is dropped, and the next whole one puts it right.

## The watch list

    'RAWC', entries, bytes (of the entries' values), nodes
    entry[entries]      size << 29 | address
    slots, slot[slots]  the values kept from the frame before
    node[nodes]         word, offset, and scale when bit 26 of word is set

Addresses are RetroAchievements' for the Wii: MEM1 from `0x00000000`, MEM2
from `0x10000000`. Up to 8192 entries and 4096 nodes; the real limit is
room, 38048 bytes for the list, a word per node and two bytes per entry.

A node is one step through a pointer, as in the PS2's list:

    address = ((parent >> shift) & mask(width)) * scale + offset

| bits of the word | |
|---|---|
| 0-11 | the parent's index |
| 12 | the parent is a node, else an entry |
| 13-15 | bytes to read |
| 16-20, 21-25 | shift, width (0: all) |
| 26 | a scale follows |
| 27 | the parent is a slot: its value from the frame before |
| 28 | not a read but an operation, `A op B`, 32 bits: A is this node's term plus its offset, B the next node's |
| 29 | on that next node: it is B |
| 29-31 | on the operation: `+ * / % & ^` |
| 30 | on B: a constant, its offset |

A slot names an entry, or a node with bit 31. With bit 30 it keeps what
the value was before it last *changed* (rcheevos' *prior*), and the slot
after it holds the same value from the frame before.

The snapshot is the entries' bytes and then the nodes' bytes, as they are
in memory. It does not carry the nodes' addresses: the client works them
out from the values. For a *prior* slot it must know what the console
saw, not what arrived, so the client puts the slot itself, in the agent's
own memory, on the list.

## Which disc it is

Before USB Loader GX RA starts a game from the drive, it works out
RetroAchievements' hash of it and sends `WBK1`: version (1), the game's ID (8),
the disc's revision, 1 when the image holds all that is hashed (0: a WBFS
without the update partition, a scrubbed disc), the hash (16 bytes), the disc's
title and the loader's (64 each, zero-filled). The client answers `WBV1`: version
(1), ID (8), state, RetroAchievements' number of the game, and the versions it
has a set for as text (200).

| State | |
|---|---|
| 0 | it is asking RetroAchievements; another answer follows |
| 1 | RetroAchievements knows this disc |
| 2 | the image leaves parts out; it stands for the disc of its region and revision |
| 3 | RetroAchievements' set is for other versions |
| 4 | no set for this game |
| 5 | RetroAchievements could not be asked (no Web API key, no answer) |
| 6 | a version it has a set for, but not a copy it knows |

From then on that hash is the ID's (in state 2, RetroAchievements'), so no
`--wii-hash` is needed, and a game replaced by another revision is noticed. The
answers are kept in the config folder's `wii` file.
