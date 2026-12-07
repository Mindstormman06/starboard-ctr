#!/usr/bin/env python3
"""Run Ninja while recording the full log and printing concise live progress.

Usage:
    ninja_progress.py LOG_FILE -- ninja [args...]

Writes every line from Ninja verbatim to LOG_FILE, displays clean progress
updates on stdout (in-place on a TTY, periodic percentage/time updates when
piped), and prints the first compiler error block to stderr if Ninja fails.
"""
from __future__ import annotations

import os
import re
import subprocess
import sys
import time
from pathlib import Path

PROGRESS_RE = re.compile(r"^\[(\d+)/(\d+)\]\s*(.*)$")
ERROR_RE = re.compile(r"(?:\berror:|fatal error:|undefined reference|FAILED:)", re.IGNORECASE)


def _fmt_elapsed(seconds: float) -> str:
    total = max(0, int(seconds))
    return f"{total // 60}m {total % 60:02d}s"


def _stage_hint(desc: str) -> str:
    lower = desc.lower()
    if "sm3dl_native_game.nro" in lower or "elf2nro" in lower:
        return "packaging sm3dl.nro"
    if "linking cxx executable" in lower or "linking c executable" in lower:
        return "linking sm3dl_native_game.elf"
    if "linking cxx static library" in lower:
        return "archiving game code"
    if "cmake_pch" in lower:
        return "building precompiled header"
    return ""


OOM_RE = re.compile(
    r"(?:Killed signal terminated program|virtual memory exhausted|Cannot allocate memory|out of memory)",
    re.IGNORECASE,
)


def _print_failure_excerpt(log_path: Path, rc: int) -> None:
    try:
        text = log_path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return
    lines = text.splitlines()
    printed = False
    for idx, line in enumerate(lines):
        if ERROR_RE.search(line):
            start = max(0, idx - 2)
            end = min(len(lines), idx + 25)
            sys.stderr.write("\n".join(lines[start:end]) + "\n")
            printed = True
            break
    if not printed:
        tail = lines[-30:]
        if tail:
            sys.stderr.write("\n".join(tail) + "\n")
    if rc == 137 or OOM_RE.search(text):
        sys.stderr.write(
            "\nHint: the compiler ran out of memory. Re-run with fewer parallel jobs "
            "(for example JOBS=2) or raise your Docker/Podman VM memory to 8 GB+ "
            "(see kit/README.md). Previously compiled files are kept.\n"
        )
    sys.stderr.flush()


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if "--" not in args:
        sys.stderr.write("usage: ninja_progress.py LOG_FILE -- ninja [args...]\n")
        return 64
    sep = args.index("--")
    if sep != 1 or sep + 1 >= len(args):
        sys.stderr.write("usage: ninja_progress.py LOG_FILE -- ninja [args...]\n")
        return 64

    log_path = Path(args[0])
    cmd = args[sep + 1 :]
    log_path.parent.mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    env["NINJA_STATUS"] = "[%f/%t] "
    env["CLICOLOR"] = "0"

    is_tty = sys.stdout.isatty()
    start = time.monotonic()
    last_print = 0.0
    last_bucket = -1
    last_hint = ""
    printed_tty = False
    saw_progress = False
    saw_up_to_date = False

    with log_path.open("w", encoding="utf-8", errors="replace") as log_file:
        proc = subprocess.Popen(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
            env=env,
        )
        assert proc.stdout is not None
        for raw_line in proc.stdout:
            log_file.write(raw_line)
            line = raw_line.rstrip("\r\n")
            if "ninja: no work to do." in line:
                saw_up_to_date = True
                continue
            m = PROGRESS_RE.match(line)
            if not m:
                continue
            done, total, desc = int(m.group(1)), int(m.group(2)), m.group(3)
            if total <= 0 or done <= 0:
                continue
            saw_progress = True
            now = time.monotonic()
            pct = (done * 100) // total
            hint = _stage_hint(desc)
            elapsed = _fmt_elapsed(now - start)
            suffix = f" ({hint})" if hint else ""
            width = len(str(total))
            msg = f"  [{done:>{width}}/{total}] {pct:3d}%  {elapsed}{suffix}"

            if is_tty:
                if done == total or done == 1 or hint != last_hint or (now - last_print) >= 0.5:
                    sys.stdout.write(f"\r{msg:<72}")
                    sys.stdout.flush()
                    printed_tty = True
                    last_print = now
                    last_hint = hint
            else:
                bucket = pct // 10
                if (
                    done == 1
                    or done == total
                    or bucket > last_bucket
                    or (hint and hint != last_hint)
                    or (now - last_print) >= 15.0
                ):
                    sys.stdout.write(msg + "\n")
                    sys.stdout.flush()
                    last_print = now
                    last_bucket = max(last_bucket, bucket)
                    last_hint = hint

        rc = proc.wait()

    if printed_tty:
        sys.stdout.write("\n")
        sys.stdout.flush()
    elif saw_up_to_date and not saw_progress:
        sys.stdout.write("  Up to date (nothing to recompile).\n")
        sys.stdout.flush()

    if rc != 0:
        _print_failure_excerpt(log_path, rc)
    return rc


if __name__ == "__main__":
    raise SystemExit(main())
