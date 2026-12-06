#!/usr/bin/env bash
# fetch-uam.sh DIR: UAM at the pinned commit with the port's patch applied.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
DIR=$1
UAM_REPO=${UAM_REPO:-https://github.com/devkitPro/uam.git}
UAM_COMMIT=${UAM_COMMIT:-5a5afc2}   # uam 1.1.0, the version devkitPro packages
rm -rf "$DIR"; git clone -q "$UAM_REPO" "$DIR" && git -C "$DIR" checkout -q "$UAM_COMMIT"
git -C "$DIR" apply "$HERE/uam-switch-library.patch"
