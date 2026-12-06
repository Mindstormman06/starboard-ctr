# Building the Switch port from your own game

This folder turns your own decrypted copy of the game into a folder for your Switch's SD card.
Nothing from the game is included in this repository, and nothing is uploaded anywhere: the
build runs on your computer, inside a container with devkitPro's official Switch toolchain.

## What you need

- A Nintendo Switch that runs homebrew (Atmosphère and the Homebrew Menu).
- Your own copy of the game, dumped from your own cartridge or console as a **decrypted** file:
  `.3ds`/`.cci` (for example GodMode9 on a 3DS: "Dump Cart (decrypted)"), `.cia` (a decrypted
  CIA) or `.cxi`; or a folder with `code.bin`, `exheader.bin`, `romfs.bin` and `exefs/`.
  Encrypted dumps are refused; this kit has no keys and no decryption. Supported version: see `supported.json`
  (the European release at first).
- A computer with Linux, macOS or Windows (WSL2), with **podman** or **docker**, about 15 GB free
  disk space and 8 GB of memory.

## Build

```
kit/build.sh "/path/to/your game.3ds"      # or .cci, .cia, .cxi, or a folder
```

The first run downloads the toolchain (about 1 GB) and then:

1. reads your dump and checks its version;
2. finds the game's functions in its executable;
3. translates them to C++, and checks that the translation is the one the shipped profile
   (`kit/profile/`) was made for: the game code is built with that profile, as the port's own
   builds are (it holds counts of how often the translated code's branches ran in a training
   run, no game code or assets; without it the game code runs about half as fast);
4. builds the console's shader compiler;
5. configures and
6. compiles the program (the longest step; `JOBS=N` sets the number of parallel jobs);
7. makes the SD card folder in `out/sd/switch/sm3dl/`.

Copy `out/sd/switch` to your SD card's `switch` folder and start the game from the Homebrew
Menu (best from a game's title override, for full memory).

The first time you play, the console compiles each shader the first time it is needed and keeps
it on the card (`switch/sm3dl/shadercache/compiled/`): the first minutes can show short stops
and simplified shading while that happens; later runs read them back.

## Settings

Hold both sticks (L3 + R3) for half a second in the game for the settings menu.

## Reporting problems

Open an issue with the bug report template: the version from the Homebrew Menu, docked or
handheld, and the files in `sdmc:/switch/sm3dl/logs/` with `sdmc:/switch/sm3dl/boot-status.txt`.
Never attach game files or anything made from your dump.
