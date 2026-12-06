#!/usr/bin/env bash
# build-uam.sh OUT_DIR: builds UAM (deko3d's shader compiler, github.com/devkitPro/uam) as a Switch
# static library for compiling shaders on the console (gfx_deko3d_shaders.h, SM3DL_HAVE_UAM).
# Output: OUT_DIR/include/uam_api.h and OUT_DIR/lib/libuam.a, with every symbol UAM defines
# renamed (uamx_ prefix) and made local except uam_compile_dksh and uam_free. Configure the Switch
# build with -DSM3DL_UAM_DIR=OUT_DIR. Needs podman (or CONTAINER=docker) and the port's toolchain
# image (port/Containerfile, BASE=...). The build kit (kit/) does the same inside its own image.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
OUT=$(realpath -m "${1:?usage: build-uam.sh OUT_DIR}")
CONTAINER=${CONTAINER:-podman}
BASE=${BASE:-localhost/sm3dl-dkp}
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
"$HERE/fetch-uam.sh" "$WORK/uam"
$CONTAINER build -q --build-arg BASE="$BASE" -t localhost/sm3dl-dkp-uam "$HERE" > /dev/null
mkdir -p "$OUT"
$CONTAINER run --rm --userns=keep-id --security-opt label=disable -v "$WORK:$WORK" -v "$HERE:$HERE" \
  -v "$(dirname "$OUT"):$(dirname "$OUT")" localhost/sm3dl-dkp-uam \
  "$HERE/build-uam-inside.sh" "$WORK/uam" "$WORK/build" "$OUT"
