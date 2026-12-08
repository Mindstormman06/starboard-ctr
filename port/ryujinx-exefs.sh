#!/usr/bin/env bash
# ryujinx-exefs.sh ELF OUTDIR PROGRAM_ID [IMAGE]: an unpacked ExeFS folder (main + main.npdm) of a Switch build for
# speed tests in Ryujinx, made from the build's ELF (the one its NRO was made from). Emulator tests only.
#
# Why (2026-12-08): Ryujinx keeps no translation cache (PPTC) for an NRO (its log says "Ptc Initialize ... (enabled:
# False)"), and it refuses an NRO whose NACP carries a title ID. So every NRO run translates the game code while it
# plays, and builds whose code costs the emulator more translation (the all-.S builds: ~1.8x the translator CPU of
# the full C++ build) look slower in short runs for that reason alone. Launched as a folder ("Loading as cart
# WITHOUT RomFS"), the program has a program ID and PPTC is on: the first run records which functions ran, every
# later run starts with them translated. Give each build its own PROGRAM_ID so their caches stay apart.
#
# Run it with port/ryujinx-test.sh: APP_PATH=OUTDIR (the game still reads its settings, arguments
# (config/extra_args.txt) and logs from sdmc:/switch/sm3dl/ as with the NRO). Build the ELF with
# -DSM3DL_SWITCH_HEAP_MB=1024 as for any emulator run. elf2nso and npdmtool come from devkitPro's switch-tools,
# here from the kit's container image (default sm3dl-kit:2-local).
set -euo pipefail
ELF=$(realpath "$1"); OUT=$2; PID=$3; IMG=${4:-sm3dl-kit:2-local}
[[ $PID =~ ^(0x)?[0-9A-Fa-f]{16}$ ]] || { echo "PROGRAM_ID: 16 hex digits, e.g. 0500000000530000" >&2; exit 2; }
PID=0x${PID#0x}
mkdir -p "$OUT"; OUT=$(realpath "$OUT")
python3 -I - "$OUT/main.json" "$PID" <<'PY'
import json, sys
path, pid = sys.argv[1], sys.argv[2]
syscalls = {f"svc{i:02X}": f"0x{i:02x}" for i in range(1, 0x80)}
json.dump({
    "name": "sm3dl-test", "program_id": pid, "program_id_range_min": pid, "program_id_range_max": pid,
    "main_thread_stack_size": "0x100000", "main_thread_priority": 44, "default_cpu_id": 0,
    "system_resource_size": "0x0", "signature_key_generation": 0, "is_retail": True, "pool_partition": 0,
    "is_64_bit": True, "address_space_type": 1, "optimize_memory_allocation": False,
    "disable_device_address_space_merge": False, "enable_alias_region_extra_size": False, "prevent_code_reads": False,
    "filesystem_access": {"permissions": "0xffffffffffffffff"}, "service_access": ["*"], "service_host": ["*"],
    "kernel_capabilities": [
        {"type": "kernel_flags", "value": {"highest_thread_priority": 59, "lowest_thread_priority": 28,
                                           "highest_cpu_id": 3, "lowest_cpu_id": 0}},
        {"type": "syscalls", "value": syscalls},
        {"type": "min_kernel_version", "value": "0x0030"},
        {"type": "handle_table_size", "value": 1023},
        {"type": "debug_flags", "value": {"allow_debug": True, "force_debug": False}},
    ],
}, open(path, "w"), indent=1)
PY
podman run --rm --userns=keep-id --security-opt label=disable -v "$(dirname "$ELF"):/elf:ro" -v "$OUT:/out" "$IMG" bash -c \
  "/opt/devkitpro/tools/bin/elf2nso /elf/$(basename "$ELF") /out/main && /opt/devkitpro/tools/bin/npdmtool /out/main.json /out/main.npdm" \
  2>&1 | grep -v "field not present" || true
rm -f "$OUT/main.json"
[ -s "$OUT/main" ] && [ -s "$OUT/main.npdm" ] || { echo "conversion failed" >&2; exit 1; }
echo "$OUT: main $(stat -c %s "$OUT/main") bytes, main.npdm with program ID $PID"
