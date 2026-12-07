#!/usr/bin/env bash
# kit/fetch-release-files.sh: fetch, verify (SHA-256), cache, and unpack the two
# release archives used by kit/inside.sh:
#   profile  <REPO> <WORK_DIR> [RESULT_FILE]
#   prebuilt <REPO> <WORK_DIR> <EXPECTED_FP> <GXX_NOW> [RESULT_FILE]
#
# Progress lines go to stdout and error/warning lines to stderr; when RESULT_FILE
# is given, the resolved local directory (or an empty file if none was used) is
# written there.
set -euo pipefail

CURL_RETRIES=${KIT_CURL_RETRIES:-3}
CURL_CONNECT_TIMEOUT=${KIT_CURL_CONNECT_TIMEOUT:-15}

valid_profile_bundle() {
  [ -d "$1/gcda" ] && [ -f "$1/hot-functions.txt" ] && compgen -G "$1/gcda/*.gcda" > /dev/null
}

verify_prebuilt_dir() {
  local dir=$1 expected_fp=$2 gxx_now=$3
  python3 -I - "$dir" "$expected_fp" "${PREBUILT_IGNORE_FINGERPRINT:-0}" "$gxx_now" <<'PY'
import json, sys
from pathlib import Path

root, expected_fp, ignore_fp = Path(sys.argv[1]), sys.argv[2], sys.argv[3] == "1"
compiler_now = sys.argv[4]
manifest_path = root / "manifest.json"
if not manifest_path.is_file():
    raise SystemExit(1)
try:
    m = json.loads(manifest_path.read_text(encoding="utf-8"))
except Exception:
    raise SystemExit(1)
if m.get("format") != "sm3dl_switch_prebuilt_runtime_v1":
    raise SystemExit(1)
if not ignore_fp and m.get("runtime_fingerprint") != expected_fp:
    raise SystemExit(1)
# Made with another compiler version (the toolchain image is brought up to date when built):
# build the runtime from source instead of linking objects of two compilers.
if m.get("compiler_version") and compiler_now and m["compiler_version"] != compiler_now:
    raise SystemExit(1)
if not (root / m.get("unwind_obj", "")).is_file():
    raise SystemExit(1)
libs = m.get("libraries", [])
if not libs:
    raise SystemExit(1)
for rel in libs:
    if not (root / rel).is_file():
        raise SystemExit(1)
PY
}

fetch_profile() {
  local repo=$1 w=$2 result_file=${3:-}
  mkdir -p "$w"

  local pgo_url="" pgo_sha256=""
  local profile_json=${PROFILE_JSON:-$repo/kit/profile/profile.json}
  if [ -f "$profile_json" ]; then
    mapfile -t _pgo_meta < <(python3 -I - "$profile_json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding="utf-8"))
print(d.get("archive_url", ""))
print(d.get("archive_sha256", ""))
PY
    )
    pgo_url=${_pgo_meta[0]:-}
    pgo_sha256=${_pgo_meta[1]:-}
  fi

  local profile_bundle=""
  if [ -n "${PROFILE_DIR:-}" ]; then
    if valid_profile_bundle "$PROFILE_DIR"; then
      profile_bundle="$PROFILE_DIR"
      echo "  Using local PGO profile folder: $profile_bundle"
    else
      echo "  Warning: PROFILE_DIR does not contain gcda/*.gcda and hot-functions.txt: $PROFILE_DIR" >&2
    fi
  elif [ -n "${PROFILE_ARCHIVE:-}" ] && [ -f "$PROFILE_ARCHIVE" ]; then
    local arch_sha
    arch_sha=$(sha256sum "$PROFILE_ARCHIVE" | awk '{print $1}')
    if valid_profile_bundle "$w/pgo-profile" && [ "$(cat "$w/pgo-profile/.archive-sha256" 2>/dev/null || true)" = "$arch_sha" ]; then
      profile_bundle="$w/pgo-profile"
      echo "  Reusing unpacked local PGO profile archive."
    else
      rm -rf "$w/pgo-profile.tmp"; mkdir -p "$w/pgo-profile.tmp"
      if zstd -d -c "$PROFILE_ARCHIVE" | tar -C "$w/pgo-profile.tmp" -m -xf - && valid_profile_bundle "$w/pgo-profile.tmp"; then
        printf '%s\n' "$arch_sha" > "$w/pgo-profile.tmp/.archive-sha256"
        rm -rf "$w/pgo-profile"; mv "$w/pgo-profile.tmp" "$w/pgo-profile"
        profile_bundle="$w/pgo-profile"
        echo "  Unpacked local PGO profile archive."
      else
        rm -rf "$w/pgo-profile.tmp"
        echo "  Warning: failed to unpack PROFILE_ARCHIVE: $PROFILE_ARCHIVE" >&2
      fi
    fi
  elif valid_profile_bundle "$repo/kit/profile"; then
    profile_bundle="$repo/kit/profile"
  else
    local dl_pgo_url="" dl_pgo_sha256=""
    if [ -n "${PROFILE_URL:-}" ]; then
      dl_pgo_url="$PROFILE_URL"
      dl_pgo_sha256="${PROFILE_SHA256:-}"
    elif [ -n "$pgo_url" ] && [ -n "$pgo_sha256" ]; then
      dl_pgo_url="$pgo_url"
      dl_pgo_sha256="$pgo_sha256"
    fi

    if valid_profile_bundle "$w/pgo-profile" && {
         { [ -z "${PROFILE_URL:-}" ] && [ -z "$pgo_sha256" ]; } ||
         { [ -n "$dl_pgo_sha256" ] && [ "$(cat "$w/pgo-profile/.archive-sha256" 2>/dev/null || true)" = "$dl_pgo_sha256" ]; } ||
         { [ -z "${PROFILE_URL:-}" ] && [ -n "$pgo_sha256" ] && [ "$(cat "$w/pgo-profile/.archive-sha256" 2>/dev/null || true)" = "$pgo_sha256" ]; }
       }; then
      profile_bundle="$w/pgo-profile"
      echo "  Reusing cached PGO profile."
    elif [ -n "$dl_pgo_url" ]; then
      echo "  Fetching verified PGO profile archive..."
      local pgo_fetch_ok=1
      if [ -f "$w/pgo-profile.tar.zst" ] && [ -n "$dl_pgo_sha256" ] && \
         printf '%s  %s\n' "$dl_pgo_sha256" "$w/pgo-profile.tar.zst" | sha256sum -c --status -; then
        echo "  Using cached PGO profile archive."
      else
        rm -f "$w/pgo-profile.tar.zst.part"
        if curl -fsSL --retry "$CURL_RETRIES" --connect-timeout "$CURL_CONNECT_TIMEOUT" \
             -o "$w/pgo-profile.tar.zst.part" "$dl_pgo_url"; then
          if [ -n "$dl_pgo_sha256" ]; then
            if printf '%s  %s\n' "$dl_pgo_sha256" "$w/pgo-profile.tar.zst.part" | sha256sum -c --status -; then
              mv "$w/pgo-profile.tar.zst.part" "$w/pgo-profile.tar.zst"
            else
              echo "  PGO profile archive checksum mismatch." >&2
              rm -f "$w/pgo-profile.tar.zst.part"
              pgo_fetch_ok=0
            fi
          else
            mv "$w/pgo-profile.tar.zst.part" "$w/pgo-profile.tar.zst"
          fi
        else
          echo "  Could not download PGO profile archive." >&2
          rm -f "$w/pgo-profile.tar.zst.part"
          pgo_fetch_ok=0
        fi
      fi
      if [ "$pgo_fetch_ok" = "1" ]; then
        rm -rf "$w/pgo-profile.tmp"; mkdir -p "$w/pgo-profile.tmp"
        if zstd -d -c "$w/pgo-profile.tar.zst" | tar -C "$w/pgo-profile.tmp" -m -xf - && \
           valid_profile_bundle "$w/pgo-profile.tmp"; then
          sha256sum "$w/pgo-profile.tar.zst" | awk '{print $1}' > "$w/pgo-profile.tmp/.archive-sha256"
          rm -rf "$w/pgo-profile"; mv "$w/pgo-profile.tmp" "$w/pgo-profile"
          profile_bundle="$w/pgo-profile"
          echo "  Verified PGO profile archive."
        else
          rm -rf "$w/pgo-profile.tmp" "$w/pgo-profile.tar.zst"
          echo "  PGO profile archive failed verification." >&2
        fi
      fi
    fi
  fi

  if [ -z "$profile_bundle" ] && [ "${KIT_ALLOW_NO_PROFILE:-0}" != "1" ]; then
    echo "profile: PGO profile archive is not available." >&2
    echo "The game code would be about twice as slow without it. Configure archive_url in" >&2
    echo "kit/profile/profile.json, pass PROFILE_ARCHIVE=/path/to/sm3dl-pgo-profile.tar.zst" >&2
    echo "(or PROFILE_DIR=...), or set KIT_ALLOW_NO_PROFILE=1 to build without it." >&2
    return 1
  fi

  if [ -n "$result_file" ]; then
    printf '%s' "$profile_bundle" > "$result_file"
  fi
}

fetch_prebuilt() {
  local repo=$1 w=$2 expected_fp=$3 gxx_now=$4 result_file=${5:-}
  mkdir -p "$w"

  local prebuilt=""
  if [ "${NO_PREBUILT:-0}" = "1" ]; then
    echo "  Prebuilt runtime disabled (NO_PREBUILT=1); building runtime from source."
  elif [ -n "${PREBUILT_DIR:-}" ]; then
    if verify_prebuilt_dir "$PREBUILT_DIR" "$expected_fp" "$gxx_now"; then
      prebuilt="$PREBUILT_DIR"
      echo "  Using local prebuilt Switch runtime: $prebuilt"
    else
      echo "  Local PREBUILT_DIR does not match this runtime revision or compiler; building from source."
    fi
  else
    local cfg_url="" cfg_sha256="" cfg_fp=""
    local prebuilt_json=${PREBUILT_JSON:-$repo/kit/prebuilt.json}
    if [ -f "$prebuilt_json" ]; then
      mapfile -t _cfg_meta < <(python3 -I - "$prebuilt_json" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1], encoding="utf-8"))
except Exception:
    d = {}
print(d.get("url", ""))
print(d.get("sha256", ""))
print(d.get("runtime_fingerprint", ""))
PY
      )
      cfg_url=${_cfg_meta[0]:-}
      cfg_sha256=${_cfg_meta[1]:-}
      cfg_fp=${_cfg_meta[2]:-}
    fi

    local dl_url="" dl_sha256=""
    if [ -n "${PREBUILT_URL:-}" ]; then
      dl_url="$PREBUILT_URL"
      dl_sha256="${PREBUILT_SHA256:-}"
    elif [ -n "$cfg_url" ] && [ -n "$cfg_sha256" ]; then
      if [ "${PREBUILT_IGNORE_FINGERPRINT:-0}" = "1" ] || [ "$cfg_fp" = "$expected_fp" ]; then
        dl_url="$cfg_url"
        dl_sha256="$cfg_sha256"
      else
        echo "  Configured prebuilt runtime matches an older source revision; building from source."
      fi
    fi

    local cached_sha_ok=1
    if [ -n "$dl_sha256" ] && [ -f "$w/prebuilt/.archive-sha256" ] && \
       [ "$(cat "$w/prebuilt/.archive-sha256" 2>/dev/null || true)" != "$dl_sha256" ]; then
      cached_sha_ok=0
    fi

    if [ "$cached_sha_ok" = "1" ] && verify_prebuilt_dir "$w/prebuilt" "$expected_fp" "$gxx_now"; then
      prebuilt="$w/prebuilt"
      echo "  Reusing cached prebuilt Switch runtime."
    elif [ -n "$dl_url" ]; then
      echo "  Fetching prebuilt Switch runtime archive..."
      local fetch_ok=1
      if [ -f "$w/prebuilt.tar.zst" ] && [ -n "$dl_sha256" ] && \
         printf '%s  %s\n' "$dl_sha256" "$w/prebuilt.tar.zst" | sha256sum -c --status -; then
        echo "  Using cached prebuilt archive."
      else
        rm -f "$w/prebuilt.tar.zst.part"
        if curl -fsSL --retry "$CURL_RETRIES" --connect-timeout "$CURL_CONNECT_TIMEOUT" \
             -o "$w/prebuilt.tar.zst.part" "$dl_url"; then
          if [ -n "$dl_sha256" ]; then
            if printf '%s  %s\n' "$dl_sha256" "$w/prebuilt.tar.zst.part" | sha256sum -c --status -; then
              mv "$w/prebuilt.tar.zst.part" "$w/prebuilt.tar.zst"
            else
              echo "  Prebuilt archive checksum mismatch; falling back to building from source." >&2
              rm -f "$w/prebuilt.tar.zst.part"
              fetch_ok=0
            fi
          else
            mv "$w/prebuilt.tar.zst.part" "$w/prebuilt.tar.zst"
          fi
        else
          echo "  Could not download prebuilt runtime; falling back to building from source." >&2
          rm -f "$w/prebuilt.tar.zst.part"
          fetch_ok=0
        fi
      fi
      if [ "$fetch_ok" = "1" ]; then
        rm -rf "$w/prebuilt.tmp"; mkdir -p "$w/prebuilt.tmp"
        if zstd -d -c "$w/prebuilt.tar.zst" | tar -C "$w/prebuilt.tmp" -m -xf - && \
           verify_prebuilt_dir "$w/prebuilt.tmp" "$expected_fp" "$gxx_now"; then
          sha256sum "$w/prebuilt.tar.zst" | awk '{print $1}' > "$w/prebuilt.tmp/.archive-sha256"
          rm -rf "$w/prebuilt"; mv "$w/prebuilt.tmp" "$w/prebuilt"
          prebuilt="$w/prebuilt"
          echo "  Verified prebuilt Switch runtime."
        else
          echo "  Prebuilt runtime archive failed verification; falling back to building from source." >&2
          rm -rf "$w/prebuilt.tmp" "$w/prebuilt.tar.zst"
        fi
      fi
    elif [ -z "$cfg_url" ]; then
      echo "  No prebuilt runtime configured yet; building runtime from source."
    fi
  fi

  if [ -n "$result_file" ]; then
    printf '%s' "$prebuilt" > "$result_file"
  fi
}

case "${1:-}" in
  profile)
    shift
    fetch_profile "$@"
    ;;
  prebuilt)
    shift
    fetch_prebuilt "$@"
    ;;
  *)
    echo "usage: $0 {profile <REPO> <WORK_DIR> [RESULT_FILE] | prebuilt <REPO> <WORK_DIR> <EXPECTED_FP> <GXX_NOW> [RESULT_FILE]}" >&2
    exit 64
    ;;
esac
