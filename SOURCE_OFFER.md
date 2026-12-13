# Corresponding source

This repository holds the shared runtime and build kit of [Starboard](https://github.com/starboard-nx)
(GPL-3.0-or-later, full text in [`LICENSES/GPL-3.0.txt`](LICENSES/GPL-3.0.txt); third-party notices in
[`LICENSES/README.md`](LICENSES/README.md)). It contains no game files, game code, game assets or keys.

A port's programs are built from three repositories:

| Program | Built from |
| --- | --- |
| The Switch program (for example `sm3dl.nro`; no game code) | this repository at the commit the port's `deps/starboard-ctr` names, and the port's own repository (for Super Mario 3D Land: [starboard-nx/sm3dl-switch](https://github.com/starboard-nx/sm3dl-switch)) |
| `sm3dl-switch-setup`, `sm3dl-aot-gen`, `starboard-kit-tools` | [starboard-nx/starboard-recomp](https://github.com/starboard-nx/starboard-recomp) at the commit the port's `deps/starboard-recomp` names |
| The title plugin (for example `sm3dl_title_aot.so`) | built on the player's computer from the player's own copy of the game |

The title plugin contains code translated from the player's game; no licence in
these repositories covers that part, and it is never distributed.

A program's version is shown in the Homebrew Menu and in the in-game settings
menu, and a port's release names the commit of each repository.
When a release also publishes the optional prebuilt runtime archive
(`kit/prebuilt.json`) or optimisation profile (`kit/profile/profile.json`), they
are built from this repository by `kit/build-prebuilt-runtime.sh` and the profile
pipeline, and contain no game code or assets.

Anyone who distributes a program built from this source must offer its
corresponding source as section 6 of the GPL requires.

This code descends from [TriAevum](https://github.com/coccofresco/TriAevum) by [coccofresco](https://github.com/coccofresco) and [Gustavo Henrique Rocha](https://github.com/GustavoHenriqueRocha), whose history and credits are kept.
