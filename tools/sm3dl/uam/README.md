# UAM on the console

The deko3d renderer needs each shader as a precompiled DKSH. A public build ships no shader pack
made from the game (the owner's decision of 2026-12-06), so the console compiles each shader the
first time a card meets it and keeps it in `sdmc:/switch/sm3dl/shadercache/compiled/`
(`runtime/three_ds_recomp/src/fast/backends/gfx_deko3d_shaders.h`).

The compiler is UAM, devkitPro's deko3d shader compiler (github.com/devkitPro/uam, uam 1.1.0,
commit 5a5afc2; its own files under a zlib-style licence, the parts imported from mesa under the
MIT licence: see the LICENSE file of that repository). It is fetched at build time, not stored
here. `uam-switch-library.patch` adds:

- `DekoCompiler::OutputDkshMemory`: the DKSH in memory, byte for byte what `OutputDksh` writes;
- `source/uam_api.h`, `source/uam_api.cpp`: `uam_compile_dksh(stage, glsl, &dksh, &size)` and
  `uam_free`;
- a static library target in meson (the executable only for native builds).

`build-uam.sh OUT_DIR` builds it with `switch-cross.ini` in a layer over the port's toolchain
image (`Containerfile`: bison, flex, meson, mako) and hides every symbol but the two API
functions (UAM is a mesa fork; the port also links mesa's GL driver for its OpenGL renderer).

Checked 2026-12-06 in Ryujinx with 30 vertex and fragment texts recorded from the game: all 30
compiled, byte-identical to devkitPro's packaged `uam` 1.1.0; 0.1 to 0.3 s per fragment stage and
up to 4 s for the largest vertex stages in the emulator.
