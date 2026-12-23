#!/usr/bin/env python3
"""Strip unreachable ARMv9.4 FEAT_GCS instructions from devkitA64 libgcc unwind-dw2.o.

Background (B46):
  devkitA64 GCC 15.2.0 compiles libgcc's unwind-dw2.o with ARMv9.4 Guarded Control
  Stack (FEAT_GCS) checks inside _Unwind_RaiseException_Phase2,
  _Unwind_ForcedUnwind_Phase2, _Unwind_RaiseException, _Unwind_ForcedUnwind,
  _Unwind_Resume, and _Unwind_Resume_or_Rethrow:

      mov     x16, #1
      chkfeat x16            ; 0xd503251f (HINT #40 -> NOP on ARMv8.0 Cortex-A57)
      cbnz    x16, <skip>
      ...
      mrs     x1, gcspr_el0  ; 0xd53b2521 (ARMv9.4 system register)
      / gcspopm              ; 0xd52b773f (ARMv9.4 GCS pop)

  On real Nintendo Switch hardware (Cortex-A57, ARMv8.0-A), chkfeat x16 is a NOP,
  so x16 stays 1 and cbnz x16 always skips the GCS instructions. However, Ryujinx
  1.3.3's ARMeilleure JIT compiles the entire CFG of _Unwind_RaiseException_Phase2
  when the first C++ exception is thrown, hits the unrecognized mrs x1, gcspr_el0
  encoding even on the untaken branch, and aborts the emulator (SIGABRT, exit 134)
  even when the exception is caught.

  Extracting unwind-dw2.o from the active toolchain's libgcc.a, replacing only
  chkfeat-guarded mrs *, gcspr_el0 and gcspopm instructions in executable ELF64
  AArch64 sections with NOP (0xd503201f), and linking the resulting object before
  -lgcc makes caught C++ exceptions survive on Ryujinx while remaining bit-for-bit
  semantically identical on Nintendo Switch hardware.
"""
from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ELF_MAGIC = b"\x7fELF"
ELFCLASS64 = 2
ELFDATA2LSB = 1
EM_AARCH64 = 183
SHT_PROGBITS = 1
SHF_EXECINSTR = 0x4

INSN_NOP = 0xD503201F
INSN_CHKFEAT_X16 = 0xD503251F
# mrs Xt, gcspr_el0: Op0=3, Op1=3, CRn=2, CRm=5, Op2=1 -> 0xd53b2520 | Rt
MASK_GCSPR_MRS = 0xFFFFFFE0
MATCH_GCSPR_MRS = 0xD53B2520
# gcspopm [Xt]: 0xd52b7720 | Rt (usually Rt=31 -> 0xd52b773f)
MASK_GCSPOPM = 0xFFFFFFE0
MATCH_GCSPOPM = 0xD52B7720
CHKFEAT_GUARD_WINDOW = 16


def iter_exec_sections(data: bytes) -> list[tuple[int, int]]:
    if len(data) < 64 or data[:4] != ELF_MAGIC:
        raise ValueError("not an ELF file")
    if data[4] != ELFCLASS64 or data[5] != ELFDATA2LSB:
        raise ValueError("expected ELF64 little-endian object")
    e_machine = struct.unpack_from("<H", data, 18)[0]
    if e_machine != EM_AARCH64:
        raise ValueError(f"expected EM_AARCH64 (183), got {e_machine}")
    e_shoff = struct.unpack_from("<Q", data, 40)[0]
    e_shentsize, e_shnum = struct.unpack_from("<HH", data, 58)
    if e_shoff == 0 or e_shnum == 0 or e_shentsize < 64:
        raise ValueError("ELF has no section header table")

    sections: list[tuple[int, int]] = []
    for i in range(e_shnum):
        sh_at = e_shoff + i * e_shentsize
        if sh_at + 64 > len(data):
            raise ValueError("truncated ELF section header table")
        sh_type = struct.unpack_from("<I", data, sh_at + 4)[0]
        sh_flags, _sh_addr, sh_offset, sh_size = struct.unpack_from("<QQQQ", data, sh_at + 8)
        if sh_type == SHT_PROGBITS and (sh_flags & SHF_EXECINSTR) != 0 and sh_size > 0:
            if sh_size % 4 != 0 or sh_offset + sh_size > len(data):
                raise ValueError(f"invalid executable section bounds at index {i}")
            sections.append((sh_offset, sh_size))
    return sections


def patch_elf_gcs_instructions(data: bytes) -> tuple[bytes, int, int]:
    """Patch chkfeat-guarded gcspr_el0 MRS and gcspopm instructions to NOP.

    Returns (patched_bytes, mrs_patched_count, popm_patched_count).
    Raises ValueError if an unguarded gcspr_el0 MRS or gcspopm is found.
    """
    buf = bytearray(data)
    mrs_count = 0
    popm_count = 0
    for sh_offset, sh_size in iter_exec_sections(data):
        chkfeat_age = CHKFEAT_GUARD_WINDOW + 1
        for off in range(sh_offset, sh_offset + sh_size, 4):
            word = struct.unpack_from("<I", buf, off)[0]
            if word == INSN_CHKFEAT_X16:
                chkfeat_age = 0
                continue
            is_mrs = (word & MASK_GCSPR_MRS) == MATCH_GCSPR_MRS
            is_popm = (word & MASK_GCSPOPM) == MATCH_GCSPOPM
            if is_mrs or is_popm:
                if chkfeat_age > CHKFEAT_GUARD_WINDOW:
                    kind = "mrs *, gcspr_el0" if is_mrs else "gcspopm"
                    raise ValueError(
                        f"refusing to patch unguarded {kind} (0x{word:08x}) at file offset 0x{off:x}"
                    )
                struct.pack_into("<I", buf, off, INSN_NOP)
                if is_mrs:
                    mrs_count += 1
                else:
                    popm_count += 1
            if chkfeat_age <= CHKFEAT_GUARD_WINDOW:
                chkfeat_age += 1
    return bytes(buf), mrs_count, popm_count


_NEEDLE_GCSPR_MRS = b"\x25\x3b\xd5"  # bytes [1:4] of 0xD53B2520 | Rt (little-endian)
_NEEDLE_GCSPOPM = b"\x77\x2b\xd5"    # bytes [1:4] of 0xD52B7720 | Rt (little-endian)


def _count_masked_insn(data: bytes, start: int, end: int, needle: bytes, low_masked: int) -> int:
    count = 0
    pos = start + 1
    while True:
        hit = data.find(needle, pos, end)
        if hit < 0:
            return count
        word_off = hit - 1
        if ((word_off - start) & 3) == 0 and (data[word_off] & 0xE0) == low_masked:
            count += 1
        pos = hit + 1


def count_elf_gcs_instructions(data: bytes) -> tuple[int, int]:
    mrs_count = 0
    popm_count = 0
    for sh_offset, sh_size in iter_exec_sections(data):
        end = sh_offset + sh_size
        mrs_count += _count_masked_insn(data, sh_offset, end, _NEEDLE_GCSPR_MRS, 0x20)
        popm_count += _count_masked_insn(data, sh_offset, end, _NEEDLE_GCSPOPM, 0x20)
    return mrs_count, popm_count


def resolve_libgcc(compiler: str, extra_flags: list[str]) -> Path:
    cmd = [compiler, *extra_flags, "-print-libgcc-file-name"]
    out = subprocess.check_output(cmd, text=True).strip()
    path = Path(out)
    if not path.is_file():
        raise FileNotFoundError(f"libgcc not found at {path} (from {' '.join(cmd)})")
    return path


def extract_member(ar_tool: str, archive: Path, member: str) -> bytes:
    # Extract to a file: on Windows "ar p" writes stdout in text mode (0x0A -> 0x0D 0x0A).
    with tempfile.TemporaryDirectory(prefix="starboard-ar-") as folder:
        subprocess.check_call([ar_tool, "x", str(archive.resolve()), member], cwd=folder)
        return (Path(folder) / member).read_bytes()


def write_if_changed(target: Path, content: bytes) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.is_file() and target.read_bytes() == content:
        try:
            os.chmod(target, 0o644)
        except OSError:
            pass
        return
    fd, tmp_name = tempfile.mkstemp(prefix=target.name + ".", dir=str(target.parent))
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(content)
        os.chmod(tmp_name, 0o644)
        os.replace(tmp_name, target)
    except Exception:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def build_synthetic_elf(text_words: list[int], rodata_words: list[int]) -> bytes:
    """Minimal valid ELF64 little-endian AArch64 relocatable object for self-tests."""
    text_bytes = b"".join(struct.pack("<I", w) for w in text_words)
    rodata_bytes = b"".join(struct.pack("<I", w) for w in rodata_words)
    ehdr_size = 64
    text_off = ehdr_size
    rodata_off = text_off + len(text_bytes)
    shoff = rodata_off + len(rodata_bytes)
    sh_null = b"\x00" * 64
    # sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size, sh_link, sh_info, sh_addralign, sh_entsize
    sh_text = struct.pack(
        "<IIQQQQIIQQ", 0, SHT_PROGBITS, SHF_EXECINSTR | 0x2, 0, text_off, len(text_bytes), 0, 0, 4, 0
    )
    sh_rodata = struct.pack(
        "<IIQQQQIIQQ", 0, SHT_PROGBITS, 0x2, 0, rodata_off, len(rodata_bytes), 0, 0, 4, 0
    )
    ehdr = bytearray(64)
    ehdr[0:4] = ELF_MAGIC
    ehdr[4] = ELFCLASS64
    ehdr[5] = ELFDATA2LSB
    ehdr[6] = 1  # EV_CURRENT
    struct.pack_into("<HHI", ehdr, 16, 1, EM_AARCH64, 1)  # ET_REL, EM_AARCH64, EV_CURRENT
    struct.pack_into("<QQ", ehdr, 32, 0, shoff)
    struct.pack_into("<IHHHHHH", ehdr, 48, 0, 64, 0, 0, 64, 3, 0)
    return bytes(ehdr) + text_bytes + rodata_bytes + sh_null + sh_text + sh_rodata


def run_self_test() -> int:
    # 1. Guarded mrs x1, gcspr_el0 and gcspopm are patched to NOP; identical bytes in .rodata stay untouched.
    guarded_text = [
        0xD2800030,       # mov x16, #1
        INSN_CHKFEAT_X16, # chkfeat x16
        0xB50000D0,       # cbnz x16, skip
        0xD53B2521,       # mrs x1, gcspr_el0
        0xD52B773F,       # gcspopm
        0xD65F03C0,       # ret
    ]
    rodata = [0xD53B2521, 0xD52B773F]
    elf = build_synthetic_elf(guarded_text, rodata)
    patched, mrs_n, popm_n = patch_elf_gcs_instructions(elf)
    assert mrs_n == 1 and popm_n == 1, (mrs_n, popm_n)
    rem_mrs, rem_popm = count_elf_gcs_instructions(patched)
    assert rem_mrs == 0 and rem_popm == 0, (rem_mrs, rem_popm)
    ro_off = 64 + len(guarded_text) * 4
    assert patched[ro_off : ro_off + 8] == elf[ro_off : ro_off + 8], "rodata must stay untouched"

    # 2. Clean object passes through byte-for-byte unchanged.
    clean_elf = build_synthetic_elf([0xD503201F, 0xD65F03C0], rodata)
    clean_out, c_mrs, c_popm = patch_elf_gcs_instructions(clean_elf)
    assert c_mrs == 0 and c_popm == 0 and clean_out == clean_elf

    # 3. Unguarded mrs *, gcspr_el0 raises ValueError instead of silently patching.
    unguarded_elf = build_synthetic_elf([0xD503201F, 0xD53B2521, 0xD65F03C0], [])
    try:
        patch_elf_gcs_instructions(unguarded_elf)
    except ValueError:
        pass
    else:
        raise AssertionError("expected ValueError on unguarded mrs gcspr_el0")

    # 4. Needle scanner matches all 32 Rt encodings and ignores unaligned / wrong-low-nibble decoys.
    decoy_words = [
        0x3B252100, 0x000000D5,  # unaligned 21 25 3b d5 across word boundary
        0xD53B2500,              # wrong low bits (0x00 instead of 0x20..0x3F)
        0xD53B2540,              # wrong low bits (0x40)
        0xD52B7700,              # wrong low bits for gcspopm
        *[MATCH_GCSPR_MRS | rt for rt in range(32)],
        *[MATCH_GCSPOPM | rt for rt in range(32)],
    ]
    decoy_elf = build_synthetic_elf(decoy_words, [0xD53B2521, 0xD52B773F])
    d_mrs, d_popm = count_elf_gcs_instructions(decoy_elf)
    assert d_mrs == 32 and d_popm == 32, (d_mrs, d_popm)

    print("patch-switch-libgcc-unwind: self-test ok")
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true", help="run built-in unit tests")
    parser.add_argument("--check-elf", type=Path, help="verify an ELF contains no GCS instructions")
    parser.add_argument("--compiler", help="Switch C/C++ compiler executable")
    parser.add_argument("--ar", default="aarch64-none-elf-ar", help="archiver executable")
    parser.add_argument("--libgcc", type=Path, help="explicit path to libgcc.a")
    parser.add_argument("--member", default="unwind-dw2.o", help="archive member to patch")
    parser.add_argument("--output", type=Path, help="destination .o path")
    parser.add_argument(
        "extra_flags",
        nargs="*",
        help="compiler flags passed to -print-libgcc-file-name (after --)",
    )
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test()

    if args.check_elf is not None:
        mrs_n, popm_n = count_elf_gcs_instructions(args.check_elf.read_bytes())
        if mrs_n != 0 or popm_n != 0:
            print(
                f"FAIL: {args.check_elf} still contains {mrs_n} gcspr_el0 MRS and {popm_n} gcspopm",
                file=sys.stderr,
            )
            return 1
        print(f"ok: {args.check_elf} has 0 gcspr_el0 MRS and 0 gcspopm")
        return 0

    if args.output is None:
        parser.error("--output is required unless --self-test or --check-elf is used")
    if args.libgcc is not None:
        libgcc = args.libgcc
    elif args.compiler is not None:
        libgcc = resolve_libgcc(args.compiler, args.extra_flags)
    else:
        parser.error("either --compiler or --libgcc is required")

    raw = extract_member(args.ar, libgcc, args.member)
    if not raw:
        raise RuntimeError(f"member {args.member} not found in {libgcc}")
    patched, mrs_n, popm_n = patch_elf_gcs_instructions(raw)
    write_if_changed(args.output, patched)
    print(
        f"patch-switch-libgcc-unwind: {libgcc}({args.member}) -> {args.output} "
        f"(patched {mrs_n} gcspr_el0 MRS, {popm_n} gcspopm)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
