#!/usr/bin/env bash
# Fetch pinned third-party source trees for offline Switch CMake configures and
# fallback UAM builds inside kit/Containerfile. Every commit SHA matches
# runtime/three_ds_recomp/cmake/dependencies/{common,switch}.cmake,
# CMake/sm3dl/host_services.cmake, and tools/sm3dl/uam/fetch-uam.sh.
set -euo pipefail

DEST=${1:?usage: fetch-deps.sh DEST_DIR}
mkdir -p "$DEST/stb"

fetch_tarball() {
  set -euo pipefail
  local name=$1 repo=$2 sha=$3
  local dir="$DEST/$name"
  rm -rf "$dir"
  mkdir -p "$dir"
  curl -fsSL "https://codeload.github.com/${repo}/tar.gz/${sha}" \
    | tar -xz --strip-components=1 -C "$dir"
  # Sanity check: directory must be non-empty.
  [ -n "$(ls -A "$dir")" ] || { echo "empty extract for $name" >&2; exit 1; }
}

export DEST
export -f fetch_tarball

# Fetch all pinned repositories in parallel; fail if any download fails.
xargs -P 5 -n 3 bash -euo pipefail -c 'fetch_tarball "$1" "$2" "$3"' _ <<'EOF'
imgui         ocornut/imgui            4806a1924ff6181180bf5e4b8b79ab4394118875
threadpool    bshoshany/thread-pool    097aa718f25d44315cadb80b407144ad455ee4f9
prism         KiritoDv/prism-processor 1de054450e7b3c5f777d2e3dfcb228ad120c329d
monocypher    LoupVaillant/Monocypher  0d85f98c9d9b0227e42cf795cb527dff372b40a4
nlohmann_json nlohmann/json            9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03
tinyxml2      leethomason/tinyxml2     321ea883b7190d4e85cae5512a12e5eaa8f8731f
libzip        nih-at/libzip            6f8a0cdd24a0dc6cce9dac4a7679da784ab124ea
spdlog        gabime/spdlog            27cb4c76708608465c413f6d0e6b8d99a4d84302
zstd          facebook/zstd            794ea1b0afca0f020f4e57b6732332231fb23c70
uam           devkitPro/uam            5a5afc2bae8b55409ab36ba45be63fcb73f68993
EOF

# Single-header stb_image.h pinned by SHA-256 (common.cmake).
STB_SHA256=c54b15a689e6a1f32c75e2ec23afa442e3e0e37e894b73c1974d08679b20dd5c
curl -fsSL -o "$DEST/stb/stb_image.h" \
  "https://raw.githubusercontent.com/nothings/stb/0bc88af4de5fb022db643c2d8e549a0927749354/stb_image.h"
echo "$STB_SHA256  $DEST/stb/stb_image.h" | sha256sum -c --quiet -
