#!/usr/bin/env bash
# Pack the PGO profile bundle (gcda/*.gcda + hot-functions.txt) into a small
# deterministic zstd archive for GitHub Releases, keeping binary counters out
# of Git history.
#
# Usage:
#   kit/pack-profile.sh PROFILE_SRC_DIR OUT_DIR [TAG]
#
# Writes:
#   OUT_DIR/sm3dl-pgo-profile-<TAG>.tar.zst
#   OUT_DIR/sm3dl-pgo-profile-<TAG>.tar.zst.sha256
set -euo pipefail

SRC=${1:?usage: kit/pack-profile.sh PROFILE_SRC_DIR OUT_DIR [TAG]}
OUT=${2:?usage: kit/pack-profile.sh PROFILE_SRC_DIR OUT_DIR [TAG]}
TAG=${3:-s1}

[ -d "$SRC/gcda" ] || { echo "missing gcda/ directory in $SRC" >&2; exit 2; }
[ -f "$SRC/hot-functions.txt" ] || { echo "missing hot-functions.txt in $SRC" >&2; exit 2; }
command -v zstd > /dev/null || { echo "zstd is required (run inside sm3dl-kit:2 or install zstd)" >&2; exit 2; }

# Audit inputs: every .gcda must have GCC gcov magic and hot-functions.txt must
# contain only hex addresses, generated stub names, and counts.
python3 -I - "$SRC" <<'PY'
import re, sys
from pathlib import Path

src = Path(sys.argv[1])
gcda_dir = src / "gcda"
for entry in sorted(gcda_dir.iterdir()):
    if not entry.is_file() or entry.suffix != ".gcda":
        raise SystemExit(f"unexpected non-.gcda entry in gcda/: {entry.name}")
gcda_files = sorted(gcda_dir.glob("*.gcda"))
if not gcda_files:
    raise SystemExit("no .gcda files found")
for p in gcda_files:
    hdr = p.read_bytes()[:4]
    if hdr not in (b"adcg", b"gcda"):
        raise SystemExit(f"unexpected magic in {p.name}: {hdr!r}")

hot_re = re.compile(r"^(?:0[xX])?[0-9A-Fa-f]{6,8}\s*(?:#\s*Execute_[A-Za-z0-9_]+\s+\d+)?\s*$")
lines = (src / "hot-functions.txt").read_text(encoding="utf-8").splitlines()
if not lines:
    raise SystemExit("hot-functions.txt is empty")
for i, line in enumerate(lines, 1):
    s = line.strip()
    if not s or s.startswith("#"):
        continue
    if not hot_re.match(s):
        raise SystemExit(f"unexpected line {i} in hot-functions.txt: {line!r}")

print(f"verified {len(gcda_files)} .gcda files and {len(lines)} hot-function entries")
PY

mkdir -p "$OUT"
ARCHIVE="$OUT/sm3dl-pgo-profile-${TAG}.tar.zst"
tar --sort=name --mtime='UTC 2026-01-01' --owner=0 --group=0 --numeric-owner \
  -C "$SRC" -cf - gcda hot-functions.txt | zstd -19 -q -f -o "$ARCHIVE"
( cd "$OUT" && sha256sum "$(basename "$ARCHIVE")" > "$(basename "$ARCHIVE").sha256" )

SHA256=$(awk '{print $1}' "${ARCHIVE}.sha256")
SIZE=$(du -h "$ARCHIVE" | cut -f1)
echo "packed: $ARCHIVE ($SIZE, sha256=$SHA256)"
echo "Set these fields in kit/profile/profile.json after uploading to GitHub Releases:"
printf '  "archive_url": "https://github.com/<owner>/<repo>/releases/download/<release-tag>/%s",\n' "$(basename "$ARCHIVE")"
printf '  "archive_sha256": "%s"\n' "$SHA256"
