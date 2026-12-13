#!/usr/bin/env python3
"""Generate reference vectors for the Thumb interpreter (ctr_thumb_interpreter.cpp)
by running random ARMv6K Thumb sequences on qemu-arm -cpu arm11mpcore.

    ctr_thumb_vectors.py OUT.json [--cases N] [--seed S] [--qemu qemu-arm] [--clang clang] [--keep DIR]

Each case is a random sequence of Thumb-1 instructions (encoded here as raw
halfwords, so no assembler chooses another encoding), followed by a literal
pool and ended by BX LR. An ARM harness restores a 4 KiB buffer from a fixed
image, sets the flags and r0-r12/SP, calls the case with BLX, and records
r0-r14, the CPSR flags and the buffer. Loads and stores use bases that point
into the buffer (r6, r7, SP) with small offsets, so every access is defined.

Needs clang (ARM target), ld.lld and qemu-arm. The JSON holds, per case, the
code bytes and their address, the registers and flags before and after, and
the bytes of the buffer that changed; ctr_thumb_interpreter_tests.cpp replays
them.
"""
import argparse
import json
import os
import random
import struct
import subprocess
import sys
import tempfile

CODE_BASE = 0x00200000      # Thumb case code, one slot per case
SLOT = 0x200
BUF = 0x00080000            # the buffer the cases read and write
BUF_SIZE = 0x1000
OUT_BASE = 0x00300000       # results written by the harness


def lsl_imm(op, imm5, rm, rd): return (op << 11) | (imm5 << 6) | (rm << 3) | rd
def addsub_reg(sub, rm, rn, rd): return 0x1800 | (sub << 9) | (rm << 6) | (rn << 3) | rd
def addsub_imm3(sub, imm3, rn, rd): return 0x1C00 | (sub << 9) | (imm3 << 6) | (rn << 3) | rd
def imm8(op, rd, imm): return 0x2000 | (op << 11) | (rd << 8) | imm
def alu(op, rm, rd): return 0x4000 | (op << 6) | (rm << 3) | rd
def hi(op, rd, rm): return 0x4400 | (op << 8) | ((rd >> 3) << 7) | ((rm >> 3) << 6) | ((rm & 7) << 3) | (rd & 7)
def ldr_pc(rd, imm): return 0x4800 | (rd << 8) | imm
def ldst_reg(opb, rm, rn, rd): return 0x5000 | (opb << 9) | (rm << 6) | (rn << 3) | rd
def ldst_imm(byte, load, imm5, rn, rd): return 0x6000 | (byte << 12) | (load << 11) | (imm5 << 6) | (rn << 3) | rd
def ldsth(load, imm5, rn, rd): return 0x8000 | (load << 11) | (imm5 << 6) | (rn << 3) | rd
def ldst_sp(load, rd, imm): return 0x9000 | (load << 11) | (rd << 8) | imm
def adr(sp, rd, imm): return 0xA000 | (sp << 11) | (rd << 8) | imm
def addsub_sp(sub, imm7): return 0xB000 | (sub << 7) | imm7
def ext(op, rm, rd): return 0xB200 | (op << 6) | (rm << 3) | rd
def push(lr, rlist): return 0xB400 | (lr << 8) | rlist
def pop(rlist): return 0xBC00 | rlist
def rev(op, rm, rd): return 0xBA00 | (op << 6) | (rm << 3) | rd
def ldstm(load, rn, rlist): return 0xC000 | (load << 11) | (rn << 8) | rlist
def bcond(cond, imm): return 0xD000 | (cond << 8) | (imm & 0xFF)
def b(imm): return 0xE000 | (imm & 0x7FF)

DATA = [0, 1, 2, 3, 4]          # destinations of random operations
READ = [0, 1, 2, 3, 4, 5, 6, 7]  # low registers that may be read
HIGH = [8, 9, 10, 11, 12]


def simple(rng):
    """One instruction that touches only registers and flags."""
    rd = rng.choice(DATA)
    rm = rng.choice(READ)
    k = rng.randrange(9)
    if k == 0:
        return lsl_imm(rng.randrange(3), rng.randrange(32), rm, rd)
    if k == 1:
        return addsub_reg(rng.randrange(2), rng.choice(READ), rm, rd)
    if k == 2:
        return addsub_imm3(rng.randrange(2), rng.randrange(8), rm, rd)
    if k == 3:
        op = rng.randrange(4)
        return imm8(op, rd, rng.randrange(256))
    if k == 4:
        return alu(rng.randrange(16), rm, rd)
    if k == 5:
        op = rng.randrange(3)  # ADD, CMP, MOV (high registers)
        dst = rng.choice(DATA + HIGH)
        src = rng.choice(READ + HIGH + [13, 15])
        if op == 1 and dst < 8 and src < 8:
            src = rng.choice(HIGH)  # CMP with two low registers is UNPREDICTABLE
        if op == 0 and dst < 8 and src < 8:
            src = rng.choice(HIGH + [13, 15])  # so is ADD (ARMv6)
        if op != 1 and dst == src:
            src = rng.choice(HIGH)
        return hi(op, dst, src)
    if k == 6:
        return ext(rng.randrange(4), rm, rd)
    if k == 7:
        return rev(rng.choice([0, 1, 3]), rm, rd)
    # shifts by register with amounts around the edges
    return alu(rng.choice([2, 3, 4, 7]), rm, rd)


def generate_case(rng, index):
    code = []           # halfwords
    sp_offset = 0       # words pushed, relative to the initial SP
    pool_refs = []      # (halfword index, rd) of LDR pc-relative loads
    n = rng.randrange(8, 40)
    while len(code) < n:
        k = rng.randrange(14)
        if k <= 4:
            code.append(simple(rng))
        elif k == 5:  # loads and stores with immediate offsets
            rd = rng.choice(DATA)
            base = rng.choice([6, 7])
            form = rng.randrange(3)
            if form == 0:
                code.append(ldst_imm(0, rng.randrange(2), rng.randrange(32), base, rd))
            elif form == 1:
                code.append(ldst_imm(1, rng.randrange(2), rng.randrange(32), base, rd))
            else:
                code.append(ldsth(rng.randrange(2), rng.randrange(32), base, rd))
        elif k == 6:  # register offset: r5 = small index first
            code.append(imm8(0, 5, rng.randrange(0, 200)))
            code.append(ldst_reg(rng.randrange(8), 5, rng.choice([6, 7]), rng.choice(DATA)))
        elif k == 7:  # SP-relative
            if sp_offset > -48:
                code.append(ldst_sp(rng.randrange(2), rng.choice(DATA), rng.randrange(64)))
            code.append(adr(rng.randrange(2), rng.choice(DATA), rng.randrange(256)))
        elif k == 8:  # PUSH / POP pairs, SP adjustments
            lst = rng.randrange(1, 32)
            lr = rng.randrange(2)
            count = bin(lst).count("1") + lr
            if sp_offset - count >= -96:
                code.append(push(lr, lst))
                sp_offset -= count
                if rng.randrange(2):
                    code.append(simple(rng))
                pl = rng.randrange(1, 32)
                pc = bin(pl).count("1")
                if sp_offset + pc <= 0:
                    code.append(pop(pl))
                    sp_offset += pc
        elif k == 9:
            delta = rng.randrange(1, 9)
            if rng.randrange(2) and sp_offset - delta >= -96:
                code.append(addsub_sp(1, delta))
                sp_offset -= delta
            elif sp_offset + delta <= 0:
                code.append(addsub_sp(0, delta))
                sp_offset += delta
        elif k == 10:  # STMIA/LDMIA r6!, then put r6 back
            lst = rng.randrange(1, 32)
            cnt = bin(lst).count("1")
            code.append(ldstm(rng.randrange(2), 6, lst))
            code.append(imm8(3, 6, cnt * 4))
        elif k == 11:  # forward conditional branch over simple instructions
            skip = rng.randrange(1, 4)
            code.append(bcond(rng.randrange(14), skip - 1))
            for _ in range(skip):
                code.append(simple(rng))
        elif k == 12:  # forward unconditional branch
            skip = rng.randrange(0, 3)
            code.append(b(skip - 1 if skip else 0x7FF))
            for _ in range(skip):
                code.append(simple(rng))
        else:  # LDR Rd, [PC, #imm]: resolved after the pool is placed
            pool_refs.append((len(code), rng.choice(DATA)))
            code.append(0)
    # Put SP back so the harness finds its frame where it left it.
    while sp_offset < 0:
        step = min(-sp_offset, 127)
        code.append(addsub_sp(0, step))
        sp_offset += step
    code.append(0x4770)  # BX LR
    if len(code) % 2:
        code.append(0x0000)  # pad (never executed)
    pool_index = len(code)
    pool = [rng.getrandbits(32) for _ in range(8)]
    base = CODE_BASE + index * SLOT
    pool_addr = base + pool_index * 2
    for at, rd in pool_refs:
        pc = base + at * 2
        aligned = (pc + 4) & ~3
        word = rng.randrange(len(pool))
        imm = (pool_addr + word * 4 - aligned) // 4
        code[at] = ldr_pc(rd, imm)
    data = b"".join(struct.pack("<H", h) for h in code) + b"".join(struct.pack("<I", w) for w in pool)
    assert len(data) <= SLOT, "case too long"
    regs = [rng.choice([rng.getrandbits(32), rng.randrange(64), 0x80000000, 0xFFFFFFFF, 0x7FFFFFFF])
            for _ in range(16)]
    regs[5] = rng.randrange(200)
    regs[6] = BUF + 0x400
    regs[7] = BUF + 0x800
    regs[13] = BUF + 0xC00
    flags = rng.randrange(16) << 28
    return {"code_base": base, "code": data.hex(), "regs_in": regs[:14], "flags_in": flags}


def harness(cases, image):
    # The harness keeps r0 in a word next to its code while it saves the others:
    # its code section is writable.
    lines = [".syntax unified", ".arch armv6k", ".arm", ".section .harness,\"awx\"", ".global _start", "_start:"]
    for i, case in enumerate(cases):
        lines += [
            f"case_{i}:",
            # restore the buffer
            "ldr r0, =buf_image", f"ldr r1, ={BUF:#x}", f"ldr r2, ={BUF_SIZE // 4}",
            f"1: ldr r3, [r0], #4", "str r3, [r1], #4", "subs r2, r2, #1", "bne 1b",
            f"ldr r0, ={case['flags_in']:#x}", "msr cpsr_f, r0",
            f"ldr sp, =regs_{i}", "ldmia sp, {r0-r12}", "ldr sp, [sp, #52]",
            f"ldr lr, ={case['code_base'] + 1:#x}", "blx lr",
            f"str r0, saved_{i}",
            f"ldr r0, =out_{i}",
            "stmib r0, {r1-r14}",
            "mrs r1, cpsr", "str r1, [r0, #60]",
            f"ldr r1, saved_{i}", "str r1, [r0]",
            # copy the buffer out
            f"add r1, r0, #64", f"ldr r0, ={BUF:#x}", f"ldr r2, ={BUF_SIZE // 4}",
            "2: ldr r3, [r0], #4", "str r3, [r1], #4", "subs r2, r2, #1", "bne 2b",
            "b 3f",
            f"saved_{i}: .word 0",
            ".ltorg",
            "3:",
        ]
    total = len(cases) * (64 + BUF_SIZE)
    lines += [
        "mov r0, #1", f"ldr r1, ={OUT_BASE:#x}", f"ldr r2, ={total}", "mov r7, #4", "svc #0",
        "mov r0, #0", "mov r7, #1", "svc #0", ".ltorg",
    ]
    lines += [".data", ".balign 4", "buf_image:"]
    lines += [".word " + ", ".join(f"{w:#x}" for w in struct.unpack(f"<{BUF_SIZE // 4}I", image))]
    for i, case in enumerate(cases):
        regs = case["regs_in"]
        lines += [f"regs_{i}: .word " + ", ".join(f"{r:#x}" for r in regs)]
    for i, case in enumerate(cases):
        lines += [f".section .tcode{i}, \"awx\"", ".balign 2", ".byte " + ", ".join(
            str(x) for x in bytes.fromhex(case["code"]))]
    lines += [".section .bufsec, \"aw\", %nobits", f".space {BUF_SIZE}"]
    lines += [".section .outsec, \"aw\", %nobits"]
    for i in range(len(cases)):
        lines += [f"out_{i}: .space {64 + BUF_SIZE}"]
    return "\n".join(lines) + "\n", total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--cases", type=int, default=400)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--qemu", default="qemu-arm")
    ap.add_argument("--clang", default="clang")
    ap.add_argument("--keep")
    args = ap.parse_args()
    rng = random.Random(args.seed)
    image = bytes(rng.getrandbits(8) for _ in range(BUF_SIZE))
    cases = [generate_case(rng, i) for i in range(args.cases)]
    asm, total = harness(cases, image)
    work = args.keep or tempfile.mkdtemp(prefix="ctr-thumb-")
    os.makedirs(work, exist_ok=True)
    src = os.path.join(work, "harness.s")
    obj = os.path.join(work, "harness.o")
    elf = os.path.join(work, "harness.elf")
    open(src, "w").write(asm)
    subprocess.run([args.clang, "--target=armv6k-none-eabi", "-c", src, "-o", obj], check=True)
    starts = [f"--section-start=.tcode{i}={c['code_base']:#x}" for i, c in enumerate(cases)]
    subprocess.run(["ld.lld", "-static", "-z", "max-page-size=0x1000", "-e", "_start", "--section-start=.harness=0x10000",
                    f"--section-start=.data=0x60000", f"--section-start=.bufsec={BUF:#x}",
                    f"--section-start=.outsec={OUT_BASE:#x}",
                    *starts, obj, "-o", elf], check=True)
    run = subprocess.run([args.qemu, "-cpu", "arm11mpcore", elf], check=True, capture_output=True)
    out = run.stdout
    assert len(out) == total, f"harness wrote {len(out)} bytes, expected {total}"
    vectors = []
    for i, case in enumerate(cases):
        rec = out[i * (64 + BUF_SIZE):(i + 1) * (64 + BUF_SIZE)]
        regs = list(struct.unpack("<16I", rec[:64]))
        buf = rec[64:]
        diff = [[o, buf[o]] for o in range(BUF_SIZE) if buf[o] != image[o]]
        lr = regs[14]
        regs_in = case["regs_in"][:14] + [lr]
        vectors.append({
            "code_base": case["code_base"], "code": case["code"],
            "regs_in": regs_in, "flags_in": case["flags_in"],
            "regs_out": regs[:15], "flags_out": regs[15] & 0xF0000000,
            "memory_changes": diff,
        })
    json.dump({"format": "ctr_thumb_vectors_v1", "reference": "qemu-arm -cpu arm11mpcore",
               "seed": args.seed, "buffer_base": BUF, "buffer_image": image.hex(),
               "cases": vectors}, open(args.out, "w"), separators=(",", ":"))
    print(f"{len(vectors)} cases -> {args.out}")


if __name__ == "__main__":
    sys.exit(main())
