# What this fork changes

An unofficial fork of [xeRAbora](https://github.com/hacan359/xerabora) by
hacan359, from 2.8.0 (`407b8e7`). It adds **the Wii as a second console**, and
applies much of that work to the PS2, together with
[an OPL fork](https://github.com/croissantpigbear/open-ps2-loader/tree/udpfs) (called
`opl-ra-udpfs` here): longer sets, sending only what changed, an achievement count in
OPL's list, and a games folder for a large library. The client, its page and everything else are
hacan359's work, and the licences are unchanged.

With hacan359's own OPL the PS2 works as before. Both consoles are served by the
same program at the same time: the PS2 keeps port 18194 and the Wii has 46464.

## Finding the changes

Every place where a file of xeRAbora's was changed has a comment with
`[WII]` or `[PS2]` in it that says what the change does and why. New files say so in
their first lines, with `[WII]` or `[new file]`.

    git grep -n '\[WII\]\|\[PS2\]'         every change
    git diff 407b8e7 -- client/src/main.c  one file against the original

## Files of xeRAbora's that changed

| file | what changed | why |
|---|---|---|
| `client/src/main.c` | a second socket; `wii_serve()` sees a packet before `console_serve()`; the Wii's options | the Wii speaks another protocol. From "this game is running, here is a snapshot" on, the loop is shared |
| | a Wii packet ends a hardcore proof still standing from a PS2 game | a Wii sends no proof, so it never counts as hardcore |
| `client/src/watchlist.c` | big-endian values, bigger lists, more kinds of pointer chains, the Wii's list format | the list of what to read is built here for every console. Its first comment lists each change and whether it is for the Wii only |
| `client/src/watchlist.h` | the functions and limits for that | |
| `client/src/snapshot.c`, `.h` | `snapshot_feed_whole()` | `wii.c` puts a Wii's packets together itself |
| `client/src/platform.c`, `.h` | `platform_wait_readable3()` | waits on the PS2's, the page's and the Wii's socket |
| `client/src/ra.c`, `raweb.c` | `XERABORA_TEST_HOST`, `XERABORA_TEST_WEB` | the tests run against a stand-in server |
| `client/src/version.h` | `-wii` after the version | so the page, the log and RetroAchievements' server can tell this fork |
| `client/src/console.c`, `.h`, `snapshot.c`, `protocol.h`, `protocol/ra_watch.h` | what the OPL fork can do and says: `RAQ1`'s last two numbers, `RAN1`, `RA1D`, `RAF1` | the PS2 part below |
| `client/src/games.c`, `.h`, `webui.c`, `.h`, `platform.c`, `udpfs.c`, `21-library.js`, `24-settings.js` | the games folder, and requests that no longer hold up the console | the PS2 part below |
| `client/Makefile` | the new sources; `make wii-data` | Android reads the list of sources from here |
| `client/ui/src/js/24-settings.js` (and the page made from it) | ABOUT asks for this fork's newest release and links to it | hacan359's newest would be offered as an update, and has no Wii |
| `.github/workflows/build.yml` | tests the Wii's side; builds and releases the client only | the OPL fork is hacan359's |
| `.gitignore`, `README.md`, `docs/DEVELOPMENT.md`, `docs/API.md`, `protocol/PROTOCOL.md` | the agent's build output, notices and links | |

**For the PS2** (`[PS2]` in the code), with the OPL fork. Operation nodes, changes only and the count were made for the Wii first:

- it follows 1440 pointer chains instead of 512. The console says how many at the end of
  `RAQ1`; one that does not gets a list of 512 as ever. The list a console has stored
  may be the other kind, so a snapshot of the wrong size makes the client try that one
  (`console_refit()`);
- it works out addresses from two memory values, by division, remainder, xor and any mask,
  as operation nodes; the client writes them as it does for a Wii (`g_ops` in
  `watchlist.c`). The console says so with a 1 at the very end of `RAQ1`. Inverted reads and
  sums that are remembered come with it. Still not possible there: last frame's value;
- a snapshot of more than three packets comes as what changed, every frame, instead of
  whole every second or third (`RA1D`: `snapshot.c`, `protocol/PROTOCOL.md`).

OPL's games list can show an achievement count (`counts.c`, asked for with `RAN1`): for the games
that were checked or played before, and those in the folder of images set on the page or
with `--games`, ZSO and CSO too (`image.c`; the client does not start those itself). It
needs the Web API key.

The games folder is made for a large library (`games.c`): the page says how far the scan
is, a scan broken off goes on the next time, a drive that is not connected leaves the
list as it was, another folder keeps what both share, and
choosing only OPL's `DVD` or `CD` gets a hint. A button opens the system's window to
choose it (`platform_pick_folder()`; Mac, Windows, and Linux with zenity or kdialog).

The page no longer holds up the console, whichever it is: its requests to the Web API are
answered on a thread of their own, and connections that a browser opens and does not
use are parked (`webui.c`, "What the page may not hold up"). Before, the page's request
for a game, sent at its start and 35 seconds after each unlock, left the console
unheard for as long as RetroAchievements took over four answers.

And with any OPL: some sets have more pointer chains than
the console follows (a PS1 game 256). As a rule achievements come first
already, but not those that go through `{recall}`, nor a subset's, and when a
snapshot gets too long all chains go. Then the achievements' chains go first, as
many as fit, if that makes more of them work. The console keeps its list, so the
client's log asks for "RA: check game support" once for such a game. All other
lists stay as they were, byte for byte. `--survey-console 21` says how many
achievements of each game cannot unlock, why, and how many this gains.

Two more changes in `watchlist.c` are not for the Wii only: a `{recall}` with
nothing remembered counts as 0, as rcheevos has it, so a few chains that
were refused are followed; and lookups use a hash table.

## New files

| file | what it is |
|---|---|
| `client/src/counts.c`, `.h` | the achievement count for OPL's games list |
| `client/src/image.c`, `.h` | reads ZSO and CSO images, for their hash |
| `client/src/wii.c`, `.h` | the Wii's protocol: sends the agent and the list, takes snapshots, finds the game's `IOS_IoctlvAsync`, answers the loader |
| `client/src/wii_data.c`, `.h` | the agent, built in (from `client/tools/embed-wii.py`) |
| `client/src/wiihash.c`, `.h` | hashes of Wii disc images (ISO, WBFS), `--wii-hash`, `--wii-survey` |
| `client/src/achwatch.c`, `.h` | `--watch-ach`, for any console |
| `wii/stub` | the code the loader starts a game with: brings up the network and fetches the agent |
| `wii/agent` | the agent: reads memory once a frame and sends it |
| `wii/wiira.h`, `ipc.h` | what the two share |
| `wii/test` | the tests |
| `protocol/WII.md` | the Wii's protocol |
| `docs/WII.md` | how to use it |
| `docs/PS2.md` | what is new for the PS2, and how to use it |
| `docs/WII-GAMES.md` | the games tried so far, and those not |

The loader's half is in USB Loader GX RA, a fork of USB Loader GX. It
carries `wii/stub/stub.bin` and keeps 64 KB of MEM2 from the game. Its build also
brings the agent; `wii/for-loader.sh` hands both over.

## How it is tested

No console and no account needed; Python 3 and a built client:

    python3 wii/test/run.py                     a stand-in server, the client and a stand-in Wii:
                                                21 achievements must unlock and one must be refused;
                                                also with 5000 addresses, 2700 chains and a lost connection
    python3 wii/test/ps2_same.py STOCK_XERABORA generated PS2 and PS1 sets: this client and a stock one
                                                must give the console the same watch list, byte for byte
    python3 wii/test/ps2_full.py [STOCK_XERABORA] a stand-in PS2, and sets with too many chains
    python3 wii/test/ps2_changes.py OPL_SOURCE [STOCK_XERABORA]
                                                the OPL fork's own code as the console, under qemu-mipsel: up to
                                                1280 chains, each achievement true for one frame, lost packets
    python3 wii/test/ps2_ops.py OPL_SOURCE [SEED...]
                                                the same console: random arithmetic in addresses, where the
                                                console and rcheevos must agree 100 frames in a row
    python3 wii/test/counts.py OPL_SOURCE       OPL's code that asks for the achievement count, with 700 games
    python3 wii/test/packed.py [ZSO_TOOL.PY]    ZSO and CSO images, whole and damaged; needs python's lz4
    python3 wii/test/folder.py                  a games folder that takes a while to read
    python3 wii/test/page.py                    the page asking the Web API while a console wants answers
    make -C wii/agent host-test                 the agent's own code under qemu-ppc
    python3 wii/test/disc.py                    the loader saying which disc it starts
    make -C wii/stub host-test                  which agent the stub runs, under qemu-ppc

A stock client needs `XERABORA_TEST_HOST` for the second: the line is in
`client/src/ra.c`.

The games played on a real Wii are in [docs/WII-GAMES.md](docs/WII-GAMES.md).
On a real PS2, with the OPL fork and games from a UDPFS server: Tony Hawk's Underground (1329
chains) and Darkwatch (operation nodes) for minutes on end with no snapshot lost and
achievements unlocked, and the numbers in OPL's list for a library of 1245 games. Not
tried there yet: this client with hacan359's OPL, and the window to choose a folder on Windows.

## Known limits

- Softcore only.
- One game at a time: with a PS2 and a Wii playing at once, the client
  goes back and forth between their sets.
- No GameCube games.
- The page's pictures and texts still speak of the PS2.
- The Wii has not been tried with the Windows, the Linux or the Android client.

## Rules for a change

- A comment with `[WII]` or `[PS2]` that says what it does and why, on the line or
  just above. `[WII]` also marks what was made for the Wii and works for all.
- A new file says at its top what it is, with `[new file]` or `[WII]`.
- What a user or the next merge has to know goes in this file too.
- The PS2's list stays as xeRAbora's unless there is a good reason:
  `wii/test/ps2_same.py`.

## Taking it back into xeRAbora

The commits are in order and each builds: the shared parts first, then the
Wii. To follow a new xeRAbora release, `git fetch upstream` and
`git rebase upstream/main`.
