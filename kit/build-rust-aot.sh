#!/usr/bin/env bash
# kit/build-rust-aot.sh: build the zero-dependency Rust AOT compiler (sm3dl-aot-gen)
# for the native host (macOS Apple Silicon / Linux) or as a static Linux x86_64 musl
# binary for embedding in the prebuilt Switch runtime archive.
#
# Usage:
#   kit/build-rust-aot.sh [--musl] [--strip] [--out-dir <DIR>]
set -euo pipefail

KIT=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
REPO=$(dirname "$KIT")
# The translator and kit tools live in starboard-recomp: STARBOARD_RECOMP_DIR, or
# the checkout beside this one (deps/starboard-recomp in a game repo).
RECOMP_WS=${STARBOARD_RECOMP_DIR:-$REPO/../starboard-recomp}
if [ ! -f "$RECOMP_WS/Cargo.toml" ]; then
  echo "error: starboard-recomp not found at $RECOMP_WS (set STARBOARD_RECOMP_DIR)" >&2
  exit 1
fi
RECOMP_WS=$(cd "$RECOMP_WS" && pwd -P)
MANIFEST="$RECOMP_WS/Cargo.toml"

MUSL=0
STRIP=0
OUT_DIR=""
while [ "$#" -gt 0 ]; do
  case "$1" in
    --musl) MUSL=1; shift ;;
    --strip) STRIP=1; shift ;;
    --out-dir) OUT_DIR=$2; shift 2 ;;
    -h|--help)
      sed -n '2,8p' "$0"
      exit 0
      ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
done

command -v cargo >/dev/null 2>&1 || {
  echo "error: cargo/rustc not found on PATH (install via https://rustup.rs/)" >&2
  exit 1
}

BUILD_ARGS=(--release --manifest-path "$MANIFEST" --bin sm3dl-aot-gen --bin starboard-kit-tools --bin sm3dl-switch-setup --bin starboard-ctr-discover --bin starboard-a64-as)
TARGET_SUBDIR="release"
if [ "$MUSL" -eq 1 ]; then
  TARGET="x86_64-unknown-linux-musl"
  if command -v rustup >/dev/null 2>&1; then
    if ! rustup target list --installed | grep -qx "$TARGET"; then
      echo "Installing Rust target $TARGET..."
      rustup target add "$TARGET"
    fi
  fi
  BUILD_ARGS+=(--target "$TARGET")
  TARGET_SUBDIR="$TARGET/release"
fi

# Strip host home/workspace paths from panic/debug locations so published
# binaries never embed the builder's filesystem paths (native or --musl).
# Later --remap-path-prefix flags take precedence in rustc, so list the broad
# $HOME prefix first and the more specific rustup/cargo/repo prefixes last.
REMAP_ARGS=()
if [ -n "${HOME:-}" ]; then
  REMAP_ARGS+=("--remap-path-prefix=${HOME}=/home")
fi
if [ -n "${RUSTUP_HOME:-}" ]; then
  REMAP_ARGS+=("--remap-path-prefix=${RUSTUP_HOME}=/rustup")
elif [ -n "${HOME:-}" ]; then
  REMAP_ARGS+=("--remap-path-prefix=${HOME}/.rustup=/rustup")
fi
if [ -n "${CARGO_HOME:-}" ]; then
  REMAP_ARGS+=("--remap-path-prefix=${CARGO_HOME}=/cargo")
elif [ -n "${HOME:-}" ]; then
  REMAP_ARGS+=("--remap-path-prefix=${HOME}/.cargo=/cargo")
fi
REMAP_ARGS+=("--remap-path-prefix=${RECOMP_WS}=/src")

if [ -n "${CARGO_ENCODED_RUSTFLAGS:-}" ]; then
  SEP=$'\x1f'
  for flag in "${REMAP_ARGS[@]}"; do
    CARGO_ENCODED_RUSTFLAGS+="${SEP}${flag}"
  done
  export CARGO_ENCODED_RUSTFLAGS
elif [ -n "${RUSTFLAGS:-}" ]; then
  export RUSTFLAGS="$RUSTFLAGS ${REMAP_ARGS[*]}"
else
  SEP=$'\x1f'
  ENCODED=""
  for flag in "${REMAP_ARGS[@]}"; do
    if [ -n "$ENCODED" ]; then
      ENCODED+="${SEP}${flag}"
    else
      ENCODED="${flag}"
    fi
  done
  export CARGO_ENCODED_RUSTFLAGS="$ENCODED"
fi

echo "Building zero-dependency Rust AOT & kit toolchain (${TARGET_SUBDIR})..."
cargo build "${BUILD_ARGS[@]}"

BIN_DIR="$RECOMP_WS/target/$TARGET_SUBDIR"
BINS=(sm3dl-aot-gen starboard-kit-tools sm3dl-switch-setup starboard-ctr-discover starboard-a64-as)
if [ "$STRIP" -eq 1 ] && command -v strip >/dev/null 2>&1; then
  for b in "${BINS[@]}"; do
    strip "$BIN_DIR/$b" || true
  done
fi

if [ -n "$OUT_DIR" ]; then
  mkdir -p "$OUT_DIR" "$OUT_DIR/licenses"
  for b in "${BINS[@]}"; do
    install -m 0755 "$BIN_DIR/$b" "$OUT_DIR/$b"
  done
  RUST_SYSROOT=$(rustc --print sysroot 2>/dev/null || true)
  if [ -n "$RUST_SYSROOT" ] && [ -f "$RUST_SYSROOT/share/doc/rust/COPYRIGHT-library.html" ]; then
    install -m 0644 "$RUST_SYSROOT/share/doc/rust/COPYRIGHT-library.html" "$OUT_DIR/licenses/rust-COPYRIGHT-library.html"
  else
    echo "warning: could not find rustc share/doc/rust/COPYRIGHT-library.html under ${RUST_SYSROOT:-<unknown>}" >&2
  fi
  if [ "$MUSL" -eq 1 ]; then
    MUSL_COPY=""
    if [ -n "$RUST_SYSROOT" ]; then
      MUSL_COPY=$(find "$RUST_SYSROOT/lib/rustlib/x86_64-unknown-linux-musl" -maxdepth 3 -iname 'COPYRIGHT*' -type f 2>/dev/null | head -n 1 || true)
    fi
    if [ -n "$MUSL_COPY" ] && [ -f "$MUSL_COPY" ]; then
      install -m 0644 "$MUSL_COPY" "$OUT_DIR/licenses/musl-COPYRIGHT.txt"
    elif [ -f "$REPO/LICENSES/musl-COPYRIGHT.txt" ]; then
      install -m 0644 "$REPO/LICENSES/musl-COPYRIGHT.txt" "$OUT_DIR/licenses/musl-COPYRIGHT.txt"
    else
      echo "warning: musl COPYRIGHT file not found for --musl release binaries" >&2
    fi
  fi
  echo "Installed Rust AOT & kit binaries to $OUT_DIR"
  ls -lh "$OUT_DIR/sm3dl-aot-gen" "$OUT_DIR/starboard-kit-tools" "$OUT_DIR/sm3dl-switch-setup" "$OUT_DIR/starboard-ctr-discover" "$OUT_DIR/starboard-a64-as" "$OUT_DIR/licenses"
else
  echo "Built Rust AOT & kit binaries in $BIN_DIR"
  ls -lh "$BIN_DIR/sm3dl-aot-gen" "$BIN_DIR/starboard-kit-tools" "$BIN_DIR/sm3dl-switch-setup" "$BIN_DIR/starboard-ctr-discover" "$BIN_DIR/starboard-a64-as"
fi
