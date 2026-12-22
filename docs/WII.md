# Achievements on a Wii

*New in this fork. It is not part of xeRAbora: please report problems with
it to this repository, not to xeRAbora's.*

You play Wii games on a real Wii; this client, on a computer in the same
network, checks the achievements and unlocks them on your account.

    Wii (USB Loader GX RA + a small agent) --Wi-Fi--> this client

Softcore only. GameCube games are not covered: they run through
Nintendont.

## What you need

- A Wii that runs homebrew, on your network.
- **USB Loader GX RA**, a build of USB Loader GX with the console's half
  inside. Copy its `boot.dol`, `icon.png` and `meta.xml` into
  `apps/usbloader_gx` on the SD card, over the files there. Do not replace
  the folder: it holds your settings and covers.
- Your games on the USB drive, as USB Loader GX has them.
- A [RetroAchievements](https://retroachievements.org) account.

## Setup

1. Build the client: `git submodule update --init third_party/rcheevos`,
   then `make -C client` (macOS: Xcode's command-line tools; Linux: libcurl's
   development files). Start `client/xerabora`.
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

## When something does not work

| | |
|---|---|
| `--watch-ach ID` | prints an achievement's logic and then each change of its state and hit counts, with the values it reads |
| `--wii-watch` | for a game that freezes: the Wii says what the game was waiting for |
| `--wii-survey [IDS]` | what of a set the Wii can read, and why not the rest |
| `--wii-port N` | another port; 0 turns the Wii off |

The log says which achievements of a set cannot unlock on the Wii, and why.
