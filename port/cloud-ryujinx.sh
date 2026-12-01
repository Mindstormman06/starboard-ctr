#!/usr/bin/env bash
# Runs a homebrew NRO in Ryujinx inside a cloud container: no GPU (Mesa's
# software Vulkan driver), no display (Xvfb), no keys, no firmware.
#
#   port/cloud-ryujinx.sh NRO [SECONDS] [-- RYUJINX ARGUMENTS]
#   EMU=/path  the folder the emulator and its home live in (default ~/cloud-emu)
#   port/cloud-ryujinx.sh --sd   prints the emulator's SD card folder
#
# What it is good for: programs that need no game data, such as
# port/dk3parts (probe of submits inside a frame) and port/dk3device (the
# port's deko3d device layer with scene parts). The game itself cannot be
# built without the dump. The emulator's GPU timestamps are not times, and a
# software renderer says nothing about speed: functional checks only.
#
# The emulator (Ryubing 1.3.3, the version on the laptop) is downloaded once
# from the project's own server, git.ryujinx.app. It does not end when the
# program returns: the script stops it after SECONDS (default 120; exit code
# 124 of timeout is the normal end). Written 2026-12-01.
set -uo pipefail
EMU=${EMU:-$HOME/cloud-emu}
SD=$EMU/home/.config/Ryujinx/sdcard
if [ "${1:-}" = --sd ]; then echo "$SD"; exit 0; fi
NRO=${1:?usage: cloud-ryujinx.sh NRO [SECONDS] [-- RYUJINX ARGUMENTS]}
SECS=${2:-120}
shift; [ $# -gt 0 ] && shift
[ "${1:-}" = -- ] && shift
VERSION=1.3.3
if [ ! -x "$EMU/ryu/publish/Ryujinx" ]; then
  mkdir -p "$EMU/ryu"
  curl -fsSL --max-time 600 -o "$EMU/ryu.tar.gz" \
    "https://git.ryujinx.app/projects/Ryubing/releases/download/$VERSION/ryujinx-$VERSION-linux_x64.tar.gz" || exit 1
  tar -xzf "$EMU/ryu.tar.gz" -C "$EMU/ryu" && chmod +x "$EMU/ryu/publish/Ryujinx" || exit 1
fi
mkdir -p "$SD/switch/sm3dl/logs" "$SD/switch/sm3dl/config"
ICD=${VK_ICD_FILENAMES:-}
for candidate in /opt/lavapipe/lvp_icd.json /usr/share/vulkan/icd.d/lvp_icd.x86_64.json /usr/share/vulkan/icd.d/lvp_icd.json; do
  [ -z "$ICD" ] && [ -f "$candidate" ] && ICD=$candidate
done
[ -n "$ICD" ] || { echo "no software Vulkan driver found (lavapipe)" >&2; exit 1; }
# xvfb-run finds a free display number (a stale lock of an earlier Xvfb made a
# fixed number fail with "x11 not available").
HOME=$EMU/home XDG_CONFIG_HOME=$EMU/home/.config SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy \
  VK_ICD_FILENAMES=$ICD DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 \
  xvfb-run -a -s "-screen 0 1920x1080x24 -nolisten tcp" \
  timeout --kill-after=10 "$SECS" "$EMU/ryu/publish/Ryujinx" --no-gui --graphics-backend Vulkan --audio-volume 0 \
  --vsync-mode Unbounded "$@" "$NRO" > "$EMU/ryujinx.log" 2>&1
CODE=$?
echo "emulator exit $CODE (124: stopped after $SECS s); log $EMU/ryujinx.log; guest aborts: $(grep -c 'Guest stack trace' "$EMU/ryujinx.log")"
