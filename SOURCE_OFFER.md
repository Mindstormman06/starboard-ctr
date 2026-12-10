# Corresponding source

This repository is the complete corresponding source of the port (GPL-3.0-or-later, full text in
`LICENSES/GPL-3.0.txt`; third-party notices in `LICENSES/README.md`). Zero game files, game code,
game assets, or keys are distributed with it: all translated game code is built locally on the
player's own computer from the player's own decrypted copy of the game and stays on that computer.

Release assets published alongside this repository contain **only** this repository's open-source
runtime, tooling, and third-party libraries named in `LICENSES/README.md` (zero game code or
assets):

- **Dump-free Switch runtime executable (`sm3dl.nro`) & manifest (`sm3dl-switch-release.json`)**
  for split-plugin setup (`sm3dl-switch-setup`) and opt-in in-game updates — audited at release
  time (`starboard-kit-tools pack-switch-release-manifest --check-elf`) to contain zero generated
  title code or assets.
- **Standalone zero-dependency setup & AOT tools (`sm3dl-switch-setup`, `sm3dl-aot-gen`,
  `starboard-kit-tools`)** — built from `tools/sm3dl/native_a32_runtime/rust_aot/` with
  `kit/build-rust-aot.sh` (static Rust + musl notices in `LICENSES/third_party/`).
- **Prebuilt Switch runtime archive (`kit/prebuilt.json`)** — static libraries of this repository's
  code and third-party libraries (`LICENSES/` bundled inside), built from the commit named in its
  `manifest.json` (`git_commit`) via `kit/build-prebuilt-runtime.sh`; `NO_PREBUILT=1 kit/build.sh`
  compiles the runtime from source instead of downloading it.
- **Optimisation profile (`kit/profile/profile.json`)** — optional GCC branch counters for
  `WHOLE_AOT_ASM_MODE=none` source builds (no code or assets).

The GPL grant covers this repository's code only. A title plugin (`sm3dl_title_aot.so`) or static
build produced locally by the user also contains code translated from the player's game; no licence
in this repository covers that part. Anyone who distributes a program built from this source must
offer its corresponding source as section 6 of the GPL requires; the commit a program was built
from is part of its version (`0.2.0-<commit>`), which the Homebrew Menu and Settings menu show.

This code descends from TriAevum by coccofresco and Gustavo Henrique Rocha
(https://github.com/coccofresco/TriAevum), whose history and credits are kept.
