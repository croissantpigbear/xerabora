# What is new for the PS2

*New in this fork. Please report problems with it here, not to xeRAbora.*

Much of this was made for the Wii first and is now being applied to the PS2. It
needs both halves from the same place: this client, and
[this OPL-RA with UDPFS](https://github.com/croissantpigbear/open-ps2-loader/releases),
udpfs-v1.2 or newer.

<p align="center">
  <img src="https://raw.githubusercontent.com/croissantpigbear/open-ps2-loader/udpfs/gfx/achievement-count.jpg" alt="OPL's games list on a TV: Crash Bandicoot The Wrath of Cortex with 38 of 87 achievements" width="600">
</p>

- **More achievements can unlock.** Some sets were too long for the console, or
  read memory in a way it could not follow. In a check of the PS2 sets on
  RetroAchievements, 1,858 achievements could not unlock before and 342 cannot now.
- **Large sets are followed every frame**, not every second or third.
- **An achievement count in OPL's games list**: how many of each game's
  achievements you have.

## Setup

xeRAbora itself is set up [as ever](USAGE.md), with the OPL-RA linked above in place
of the one named there. Then:

1. In SETTINGS, save your Web API key. The achievement count needs it.
2. Under GAMES ON THIS PC, choose the folder with your PS2 games, the one with
   `DVD` and `CD` in it. The client reads a part of each image to find out which
   game it is: `.iso`, `.zso` and `.cso`. A large library takes a while the first
   time; you can close the client, and it goes on from there the next time.
   Without a folder, OPL shows the count only for games that you checked or played.
3. Start OPL. The counts appear a few seconds after the list. OPL asks once each
   time it starts, so after a game they are up to date.
4. For a game that you had checked with an older version, run "RA: check game
   support" once more.

## Good to know

- The client can run beside
  [UDPFS Server](https://github.com/croissantpigbear/udpfs-server). Start the server
  first; it then supplies the games, and this client the achievements.
- Tried on a real PS2 with games from UDPFS Server and the client on a Mac. Not
  tried: games from USB with this version, and this client with hacan359's OPL. The
  window to choose the folder has not been tried on Windows or Linux; the path can
  be typed in.
- Softcore only.
