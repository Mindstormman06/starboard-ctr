# Building the Switch port from your own game

This folder turns your own decrypted copy of the game into a folder for your Switch's SD card.
Nothing from the game is included in this repository, and nothing is uploaded anywhere: the
build runs locally on your computer, inside a container with devkitPro's official Switch toolchain.

## What you need

- A Nintendo Switch that runs homebrew (Atmosphère and the Homebrew Menu).
- Your own copy of the game, dumped from your own cartridge or console as a **decrypted** file:
  `.3ds`/`.cci` (for example GodMode9 on a 3DS: "Dump Cart (decrypted)"), `.cia` (a decrypted
  CIA) or `.cxi`; or a folder with `code.bin`, `exheader.bin`, `romfs.bin` and `exefs/`.
  Encrypted dumps are refused; this kit has no keys and no decryption. Supported version: see
  `supported.json` (the European release at first).
- A computer with Linux, macOS, or Windows, about 15 GB of free disk space, and 8 GB of memory:
  - **Linux / macOS:** **Podman** or **Docker**.
  - **Windows:** **Docker Desktop** (with the default WSL2 backend) from PowerShell/Command Prompt,
    or `kit/build.sh` inside a WSL2 Linux shell with Docker/Podman.
  - On macOS (and with Docker Desktop on Windows) the build runs in Podman's or Docker's virtual
    machine: give it at least 8 GB of memory and all CPU cores in its settings (Podman:
    `podman machine set --memory 8192 --cpus N`). The kit uses one parallel job per 1.5 GB of
    that memory.

## Build

### Linux and macOS (or Windows inside WSL2)

```bash
kit/build.sh "/path/to/your game.3ds"      # or .cci, .cia, .cxi, or a folder
```

(Running `kit/build.sh` with no argument in a terminal lets you drag and drop your dump straight into
the terminal window.)

### Windows (Docker Desktop)

**Double-click `kit\build.cmd`** in File Explorer to pick your dump (or **drag and drop** your
`.3ds`, `.cci`, `.cia`, `.cxi`, or extracted folder straight onto `kit\build.cmd`), or run it from
Command Prompt or PowerShell:

```bat
kit\build.cmd "C:\path\to\your game.3ds"
```

(`kit\build.cmd` launches `kit\build.ps1` with `-ExecutionPolicy Bypass`, so it works out of the
box on stock Windows even from a downloaded ZIP, and keeps the window open when started from File
Explorer; you can also invoke `.\kit\build.ps1` directly.)

You can pass a custom output folder as a second argument (`kit\build.cmd "C:\game.3ds" "C:\out"`).
To limit parallel compiler jobs, set `JOBS` before running (`JOBS=8 kit/build.sh ...` on Linux/macOS,
or `$env:JOBS = "8"; kit\build.cmd ...` in PowerShell).

## What the kit does

The kit first checks that your dump is decrypted and supported before downloading anything, then on
the first run builds the local container image (downloading devkitPro's Switch toolchain and pinned
open-source dependency sources, about 1 GB total), and:

1. reads your dump and checks its version;
2. finds the game's functions in its executable;
3. translates them to C++ in parallel and checks that the translation matches the verified
   profile-guided optimisation (PGO) archive referenced by `kit/profile/profile.json` (GCC branch
   counts and hot-function addresses from a training run; no game code or assets; without it the
   game code runs roughly half as fast);
4. fetches and verifies the prebuilt Switch runtime archive (`kit/prebuilt.json`, built without any
   game files) — or builds the runtime and shader compiler (UAM) from the baked dependency sources
   automatically if `NO_PREBUILT=1` is set or no matching release archive is available;
5. configures and
6. compiles the translated game code and links `sm3dl.nro`;
7. creates the SD card folder in `out/sd/switch/sm3dl/`.

Copy `out/sd/switch` to your SD card's `switch` folder and start the game from the Homebrew
Menu (see "Playing").

## Build options

- `JOBS=N` — number of parallel translation and compilation jobs (defaults to your CPU threads,
  capped at one per 1.5 GB of available memory).
- `NO_PREBUILT=1` — skip the prebuilt Switch runtime archive and compile the entire runtime and
  UAM from source inside the container (works offline once the container image is built).
- `KIT_ALLOW_NO_PROFILE=1` — continue without the PGO profile if you are experimenting with an
  unmatched translation (game code will run significantly slower).

## Playing

- Start the Homebrew Menu from a game's title override (hold R while starting any game): the
  port needs full memory, which the album's applet mode does not provide.
- The first time each shader is needed the console compiles it and keeps it on the card
  (`switch/sm3dl/shadercache/compiled/`); while it compiles (a fraction of a second) that object
  is not drawn yet. The first minutes of a new area can show this; later runs read the shaders
  back from the card and it does not happen again.
- Saves are kept in `sdmc:/switch/sm3dl/savedata/`. To update the port, build again with a newer
  version of this repository and copy `out/sd/switch` over the old folder: your saves, settings,
  and compiled shaders stay intact.

## Settings

Hold both sticks (L3 + R3) for half a second in the game. The rows:

- **Show pictures per second**: a counter in the corner.
- **60 pictures per second**: the game runs its logic 30 times a second; with this on (the
  default) the port draws a blended picture between two steps.
- **Lower resolution when slow**: drops the resolution a little while a scene is too heavy.
- **Keep 60 when the GPU is busy** (docked): draws a blended picture at a lower resolution instead
  of skipping it when the GPU is short of time.
- **Shorter input delay**: how soon the picture follows the controller (half is the default).
- **Sound delay**: shorter values bring the sound closer to the picture, with a risk of crackle.

Rows marked as acting at the next start take effect when the game is started again.

## Troubleshooting

- **"This dump is encrypted"** — The kit has no keys and cannot decrypt dumps. Re-dump your own
  cartridge or installed title decrypted (for example GodMode9's *"Dump Cart (decrypted)"* or
  *"Build CIA (decrypted)"*).
- **"This game version is not supported yet"** — Check `kit/supported.json` for the currently
  supported region(s) (the European release at first).
- **Docker / Podman not running or Windows containers** — Start Docker Desktop (or
  `podman machine start` on macOS) before running the kit. On Windows, Docker Desktop must be set
  to **Linux containers** (right-click the Docker tray icon if it is in Windows containers mode).
- **Compilation killed mid-build (out of memory)** — Give Docker Desktop / Podman at least 8 GB of
  memory in its settings, or reduce parallel jobs (`JOBS=2 kit/build.sh ...` /
  `$env:JOBS = "2"; kit\build.cmd ...`). Full compiler output is saved in `out/.work/build.log`.
- **"Full memory mode required" on the Switch** — You opened the Homebrew Menu from the Album
  (applet mode). Return to the HOME Menu, **hold R while starting any installed game**, and launch
  the port from there.
- **"Missing game files in `sdmc:/switch/sm3dl/`"** — Copy the entire `out/sd/switch` folder
  (not only `sm3dl.nro`) onto your SD card so `sm3dl/game/` and `sm3dl/resources.o2r` are next to
  `sm3dl/sm3dl.nro`.

## Reporting problems

Open an issue with the bug report template: the version from the Homebrew Menu, docked or
handheld, and the files in `sdmc:/switch/sm3dl/logs/` with `sdmc:/switch/sm3dl/boot-status.txt`.
Never attach game files or anything made from your dump.
