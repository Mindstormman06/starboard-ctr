#!/usr/bin/env bash
# build-uam.sh OUT_DIR: builds UAM (deko3d's shader compiler, github.com/devkitPro/uam) as a Switch
# static library for compiling shaders on the console (gfx_deko3d_shaders.h, SM3DL_HAVE_UAM).
# Output: OUT_DIR/include/uam_api.h and OUT_DIR/lib/libuam.a, with every symbol UAM defines
# renamed (uamx_ prefix) and made local except uam_compile_dksh and uam_free (UAM is a mesa fork, and the port also links mesa's GL driver for its OpenGL
# renderer). Configure the Switch build with -DSM3DL_UAM_DIR=OUT_DIR.
# Needs podman (or CONTAINER=docker) and the port's toolchain image (port/Containerfile).
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
OUT=$(realpath -m "${1:?usage: build-uam.sh OUT_DIR}")
UAM_REPO=${UAM_REPO:-https://github.com/devkitPro/uam.git}
UAM_COMMIT=${UAM_COMMIT:-5a5afc2}   # uam 1.1.0, the same version as devkitPro's packaged uam
CONTAINER=${CONTAINER:-podman}
BASE=${BASE:-localhost/sm3dl-dkp}
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
git clone -q "$UAM_REPO" "$WORK/uam" && git -C "$WORK/uam" checkout -q "$UAM_COMMIT"
git -C "$WORK/uam" apply "$HERE/uam-switch-library.patch"
$CONTAINER build -q --build-arg BASE="$BASE" -t localhost/sm3dl-dkp-uam "$HERE" > /dev/null
mkdir -p "$OUT"
$CONTAINER run --rm --userns=keep-id --security-opt label=disable -v "$WORK:$WORK" -v "$HERE:$HERE" \
  -v "$(dirname "$OUT"):$(dirname "$OUT")" localhost/sm3dl-dkp-uam bash -euo pipefail -c "
  meson setup --cross-file '$HERE/switch-cross.ini' '$WORK/build' '$WORK/uam' > '$WORK/meson.log'
  ninja -C '$WORK/build' -j\$(nproc) > '$WORK/ninja.log'
  B=/opt/devkitpro/devkitA64/bin/aarch64-none-elf
  \$B-ld -r --whole-archive '$WORK/build/libuam.a' -o '$WORK/uam_all.o'
  # Every symbol UAM defines gets a prefix (the linker merges COMDAT groups - vtables, inline
  # functions - by name, local or not), then all but the API are made local.
  \$B-nm --defined-only '$WORK/uam_all.o' | awk '{print \$3}' | grep -v -x -e uam_compile_dksh -e uam_free -e '' | sort -u | awk '{print \$1\" uamx_\"\$1}' > '$WORK/rename.txt'
  \$B-objcopy --redefine-syms='$WORK/rename.txt' '$WORK/uam_all.o'
  \$B-objcopy --keep-global-symbol=uam_compile_dksh --keep-global-symbol=uam_free '$WORK/uam_all.o'
  mkdir -p '$OUT/include' '$OUT/lib'; rm -f '$OUT/lib/libuam.a'
  \$B-gcc-ar rcs '$OUT/lib/libuam.a' '$WORK/uam_all.o'
  cp '$WORK/uam/source/uam_api.h' '$OUT/include/'
  echo \"global symbols: \$(\$B-nm -g --defined-only '$OUT/lib/libuam.a' | grep -c ' [TDBR] ')\""
