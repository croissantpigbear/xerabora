# Achievements on a Wii

*New in this fork. It is not part of xeRAbora: please report problems with
it to this repository, not to xeRAbora's.*

You play Wii games on a real Wii; this client, on a computer in the same
network, checks the achievements and unlocks them on your account.

    Wii (USB Loader GX RA + a small agent) --Wi-Fi--> this client

A work in progress: [the games tried so far](WII-GAMES.md).

Softcore only. GameCube games are not covered: they run through
Nintendont.

## What you need

- A Wii that runs homebrew, on your network.
- **[USB Loader GX RA](https://github.com/croissantpigbear/usbloadergx-ra)**, a
  build of USB Loader GX with the console's half inside.
  [Retro Shelf](https://github.com/croissantpigbear/retro-shelf) puts it on the
  SD card. By hand: copy its `boot.dol`, `icon.png` and `meta.xml` into
  `apps/usbloader_gx` on the SD card, over the files there. Do not replace
  the folder: it holds your settings and covers.
- Your games on the USB drive, as USB Loader GX has them.
- A [RetroAchievements](https://retroachievements.org) account.

## Setup

1. Download the client from this fork's
   [Releases](https://github.com/croissantpigbear/xerabora/releases) and start it:
   - **Mac** (`xerabora-macos.zip`): unzip it, then in Terminal
     `xattr -d com.apple.quarantine ~/Downloads/xerabora` once (it is not signed
     by Apple) and `~/Downloads/xerabora` to start it.
   - **Windows** (`xerabora.exe`): if Windows warns, press More info, Run anyway.
     Let it through the firewall when asked. Not tried with a Wii yet.
   - **Linux**: `chmod +x` the file and run it. Not tried with a Wii yet.

   Its page opens in the browser: <http://127.0.0.1:18280>.
2. On its page, in SETTINGS, sign in and save your Web API key.
3. Nothing to do for your games: USB Loader GX RA tells the client which disc it
   starts, and says before the game does when RetroAchievements has no set for
   that version. The first start of each game takes a few seconds longer. (With
   an older loader, or a disc in the drive, let the client learn the hashes
   once: `client/xerabora --wii-hash /Volumes/USB/wbfs`.)
4. Start a game. The loader finds the computer by itself. If it does not,
   set the address under Settings, RetroAchievements.

A Wii sends to UDP port 46464; allow it in the computer's firewall. The
agent starts about ten seconds into a game.

Ocarina is not needed, and with RetroAchievements on, the loader leaves
out cheat codes and `gameconfig.txt`.

## Building it yourself

    git clone https://github.com/croissantpigbear/xerabora
    cd xerabora
    git submodule update --init third_party/rcheevos
    make -C client
    client/xerabora

It needs a C compiler: Xcode's command-line tools on a Mac; on Linux also
libcurl's development files.

## When something does not work

| | |
|---|---|
| `--watch-ach ID` | prints an achievement's logic and then each change of its state and hit counts, with the values it reads |
| `--wii-watch` | for a game that freezes: the Wii says what the game was waiting for |
| `--wii-survey [IDS]` | what of a set the Wii can read, and why not the rest |
| `--wii-port N` | another port; 0 turns the Wii off |

The log says which achievements of a set cannot unlock on the Wii, and why.
