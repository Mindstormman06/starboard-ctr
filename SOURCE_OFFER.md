# Corresponding source

This repository is the complete corresponding source of the port (GPL-3.0-or-later, full text in
`LICENSES/GPL-3.0.txt`; third-party notices in `LICENSES/README.md`). No built program is
distributed with it: the build kit (`kit/`) builds the Switch program on the player's own computer
from the player's own decrypted copy of the game, and the translated game code, the program and the
SD card folder it makes stay on that computer.

The release page carries two files that the kit downloads so a player's computer has less to do:
the port's Switch runtime, compiled (static libraries of this repository's code and of the
third-party libraries named in `LICENSES/README.md`, with the `LICENSES/` folder inside the
archive; no game code), and the optimisation profile of the translated game code (branch counters,
no code). The runtime archive's `manifest.json` names the commit it was built from (`git_commit`):
that commit of this repository is its complete corresponding source, `kit/build-prebuilt-runtime.sh`
builds the same archive from it, and `NO_PREBUILT=1 kit/build.sh ...` makes the kit compile the
runtime itself instead of downloading it.

The GPL grant covers this repository's code only. A program built with the kit also contains code
translated from the player's game; no licence in this repository covers that part. Anyone who
distributes a program built from this source must offer its corresponding source as section 6 of
the GPL requires; the commit a program was built from is part of its version (`0.1.0-<commit>`),
which the Homebrew Menu shows.

This code descends from TriAevum by coccofresco and Gustavo Henrique Rocha
(https://github.com/coccofresco/TriAevum), whose history and credits are kept.
