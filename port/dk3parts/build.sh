#!/usr/bin/env bash
# Builds dk3parts.nro (the probe of submits inside a frame, see main.cpp).
# Run it inside the Switch toolchain container, in this directory:
#   laptop:  DKP_WORKDIR=<this directory> ./dkp.sh ./build.sh
#   cloud:   docker run --rm -v "$PWD:$PWD" -w "$PWD" devkitpro/devkita64 ./build.sh
# Then: copy dk3parts.nro to the emulator's or the card's switch/ folder and
# start it from the Homebrew Menu (or run it with port/ryujinx-headless.sh).
# It measures for about 20 seconds with a black screen, prints its report,
# and writes it to sdmc:/switch/sm3dl/logs/dk3parts.txt.
# The .nro is a build product: do not commit it.
set -euo pipefail
D=${DEVKITPRO:-/opt/devkitpro}
A="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE"
"$D/devkitA64/bin/aarch64-none-elf-g++" $A -O2 -std=gnu++17 -Wall -D__SWITCH__ -I"$D/libnx/include" \
  -c main.cpp -o main.o
"$D/devkitA64/bin/aarch64-none-elf-g++" -specs="$D/libnx/switch.specs" $A main.o -L"$D/libnx/lib" -ldeko3d -lnx \
  -o dk3parts.elf
"$D/tools/bin/nacptool" --create "dk3parts" "sm3dl port" "1.0" dk3parts.nacp > /dev/null
"$D/tools/bin/elf2nro" dk3parts.elf dk3parts.nro --nacp=dk3parts.nacp > /dev/null
ls -l dk3parts.nro
