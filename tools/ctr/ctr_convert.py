#!/usr/bin/env python3
"""Converte um jogo de 3DS (cópia decriptada) em código nativo e roda o boot probe.

  ctr_convert.py <jogo.3ds> --work <pasta> [--jobs 2] [--run] [--vblanks 60]
                 [--complete-gpu-work] [--shaders] [--force]
                 [--window [--window-seconds 20]]

Etapas (cada uma pula se a saída já é mais nova que a entrada, salvo --force):
  1. extract   ncch_extract.py         -> <work>/extract/{exheader,code,romfs}.bin
  2. generate  sm3dl-aot-gen --emit-cpp -> <work>/extract/ + <work>/cpp (256 shards)
  3. build     build_title_boot_probe.sh -> <work>/build/ctr_title_boot_probe (-O0)
     --run roda o probe: <work>/build/title/{report.json,stderr.log}
     --complete-gpu-work conclui o trabalho da GPU sem desenhar (o jogo não
               fica parado esperando a P3D do primeiro quadro)
  --window     em vez do probe, monta o executável com janela (sm3dl_native_game,
               Vulkan, perfil de título pelo program id) com
               build_title_window.sh; com --run roda --window-seconds e grava
               PNGs do quadro apresentado em <work>/shots
  --shaders    extrai a RomFS e tira os registradores PICA dos materiais CGFX
               (<work>/shaders/regs.txt + .luz), quando o jogo usa CGFX.

Nada é específico de um título: o perfil de título (ctr_title_profile.h) vem
do program id do ExHeader. A descoberta e geração usam o binário Rust
sm3dl-aot-gen (kit/build-rust-aot.sh).
"""
from __future__ import annotations

import argparse
import importlib.util
import os
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
A32 = REPO / "tools/sm3dl/native_a32_runtime"
sys.path.insert(0, str(Path(__file__).resolve().parent))
import ncch_extract  # noqa: E402


def fresh(outputs: list[Path], inputs: list[Path]) -> bool:
    if not all(path.exists() for path in outputs):
        return False
    newest_input = max(path.stat().st_mtime for path in inputs)
    return min(path.stat().st_mtime for path in outputs) >= newest_input


def run(step: str, command: list[str], **kwargs) -> None:
    print(f"== {step}", flush=True)
    result = subprocess.run(["nice", *map(str, command)], **kwargs)
    if result.returncode:
        sys.exit(f"{step}: falhou (código {result.returncode})")


def find_rust_bin(name: str) -> Path | None:
    if os.environ.get("CTR_CONVERT_RUST", "1") == "0":
        return None
    cand = A32 / "rust_aot" / "target" / "release" / name
    if cand.is_file() and os.access(cand, os.X_OK):
        return cand
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("rom", type=Path)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--run", action="store_true")
    parser.add_argument("--vblanks", type=int, default=60)
    parser.add_argument("--complete-gpu-work", action="store_true")
    parser.add_argument("--shaders", action="store_true")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--window", action="store_true")
    parser.add_argument("--window-seconds", type=int, default=20)
    args = parser.parse_args()

    rust_aot = find_rust_bin("sm3dl-aot-gen")
    rust_kit = find_rust_bin("starboard-kit-tools")
    if rust_aot is None:
        sys.exit(
            "missing Rust AOT binary sm3dl-aot-gen: build it once with 'bash kit/build-rust-aot.sh'"
        )

    extract, cpp, build = args.work / "extract", args.work / "cpp", args.work / "build"
    rom_files = [extract / name for name in ("exheader.bin", "code.bin", "romfs.bin")]
    if args.force or not fresh(rom_files, [args.rom]):
        if rust_kit is not None:
            run("extract (Rust)", [rust_kit, "extract-dump", "--allow-any", args.rom, extract])
        else:
            print("== extract", flush=True)
            try:
                info = ncch_extract.extract(args.rom, extract)
            except ncch_extract.ExtractError as error:
                sys.exit(f"extract: {error}")
            print(f"{info['product']} ({info['program_id']:016X}): code.bin {info['code_size']} bytes")
    exheader, code, romfs = rom_files

    program, selection = extract / "aot_program.json", extract / "functions.json"
    manifest = cpp / "sm3dl_whole_aot_generated.cpp"
    if args.force or not fresh([program, selection, manifest], [code, exheader, rust_aot]):
        run(
            "discover + generate C++ (Rust one-shot)",
            [
                rust_aot,
                "--emit-cpp",
                "--code", code,
                "--exheader", exheader,
                "--profile", "title",
                "--no-sm3dl-defaults",
                "--write-program-dir", extract,
                "--shards", "256",
                "--out-dir", cpp,
            ],
        )

    if args.window:
        command = [REPO / "tools/ctr/build_title_window.sh", "--work", args.work,
                   "--jobs", str(args.jobs), "--seconds", str(args.window_seconds)]
        command += ["--run"] if args.run else []
        run("build janela" + (" + rodar" if args.run else ""), command)
        return 0

    command = [REPO / "tools/ctr/build_title_boot_probe.sh", "--shards", cpp,
               "--code-bin", code, "--exheader", exheader, "--romfs", romfs,
               "--build", build, "--jobs", str(args.jobs), "--vblanks", str(args.vblanks)]
    command += ["--run"] if args.run else []
    command += ["--complete-gpu-work"] if args.complete_gpu_work else []
    run("build" + (" + boot probe" if args.run else ""), command)

    if args.shaders:
        files, shaders = args.work / "romfs", args.work / "shaders"
        if args.force or not (files.exists() and fresh([files], [romfs])):
            run("romfs", [sys.executable, "-I", REPO / "tools/sm3dl/romfs_extract.py", romfs, files])
        shaders.mkdir(parents=True, exist_ok=True)
        run("shaders", [sys.executable, "-I", REPO / "tools/sm3dl/cgfx_tev_registers.py",
                        files, shaders / "regs.txt", "--census"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
