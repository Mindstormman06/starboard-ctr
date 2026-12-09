#!/usr/bin/env python3
"""The struct offsets the generated AArch64 game code uses live in the Rust translator's `OFF_*` constants
(rust_aot/.../abi.rs) and the C++ layout they describe, pinned by `static_assert(offsetof(...))` in
sm3dl_whole_aot_asm_helpers.cpp. A drift between them makes the game code read or write the wrong field with no error
(backlog B54). This test parses both and checks that every constant with a C++ assert has the asserted value.
The NativeA32Memory fields (private, in a header that is not edited) are measured by a host test instead
(TestMemoryTranslatorOffsets in sm3dl_native_a32_process_tests.cpp); their expected values are read from it.
Run: python3 tools/sm3dl/native_a32_runtime/test_aot_abi_offsets.py"""
import re
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
RUST_ABI = HERE / "rust_aot" / "crates" / "starboard_arm32_to_a64" / "src" / "abi.rs"
CPP_ASSERTS = REPO / "tools" / "sm3dl" / "native_game_runtime" / "sm3dl_whole_aot_asm_helpers.cpp"
CPP_MEMORY_TEST = REPO / "tools" / "sm3dl" / "native_game_runtime" / "sm3dl_native_a32_process_tests.cpp"

# Constant (without its OFF_ prefix) -> the C++ assert that pins it: (type, member, offset added to the member's offset).
CPP_MAP = {
    "STATE_R": ("Sm3dlAotArchitecturalState", "R", 0),
    "STATE_FLAG_N": ("Sm3dlAotArchitecturalState", "Flags", 0),
    "STATE_FLAG_Z": ("Sm3dlAotArchitecturalState", "Flags", 1),
    "STATE_FLAG_C": ("Sm3dlAotArchitecturalState", "Flags", 2),
    "STATE_FLAG_V": ("Sm3dlAotArchitecturalState", "Flags", 3),
    "CTX_MEMORY": ("Sm3dlWholeAotContext", "Memory", 0),
    "CTX_STATS": ("Sm3dlWholeAotContext", "Stats", 0),
    "CTX_BLOCKS_REM": ("Sm3dlWholeAotContext", "BlocksRemaining", 0),
    "CTX_BLOCK_GATE": ("Sm3dlWholeAotContext", "BlockEntryGate", 0),
    "STATS_DIRECT_CALLS": ("Sm3dlWholeAotStats", "DirectCalls", 0),
    "STATS_SVC_EXITS": ("Sm3dlWholeAotStats", "SvcExits", 0),
    "STATS_BLOCK_LIMIT_EXITS": ("Sm3dlWholeAotStats", "BlockLimitExits", 0),
    "STATS_MEMORY_FAULTS": ("Sm3dlWholeAotStats", "MemoryFaults", 0),
    "GUEST_FPSCR": ("a32::GuestState", "fpscr", 0),
    "GUEST_TPIDR": ("a32::GuestState", "thread_pointer", 0),
    "GUEST_VFP": ("a32::GuestState", "vfp", 0),
    "GUEST_EXCL_ADDR": ("a32::GuestState", "exclusive_address", 0),
    "GUEST_EXCL_TOKEN": ("a32::GuestState", "exclusive_token", 0),
    "GUEST_EXCL_SIZE": ("a32::GuestState", "exclusive_size", 0),
    "GUEST_EXCL_VALID": ("a32::GuestState", "exclusive_valid", 0),
}
# The NativeA32Memory fields: pinned by the host test (B54 part 3); the MEM_REL_* ones are differences of them.
MEMORY_TEST_PINNED = {"MEM_RANGE_GEN", "MEM_RANGE_GEN_BIAS", "MEM_VERSIONS_VALID", "MEM_FLAT_READ", "MEM_FAST_GROUPS"}
# Constants with no direct C++ static_assert: STATE_PRESERVED_CPSR (follows Flags[4] directly at offset 68) and the
# MEM_REL_* differences (each checked below against MEM_X - MEM_FAST_GROUPS).
UNPINNED = {"STATE_PRESERVED_CPSR", "MEM_REL_RANGE_GEN", "MEM_REL_RANGE_GEN_BIAS", "MEM_REL_VERSIONS_VALID",
            "MEM_REL_FLAT_READ"} | MEMORY_TEST_PINNED


def rust_offsets():
    values = {}
    for m in re.finditer(r"pub const OFF_([A-Z0-9_]+):\s*[iu]32\s*=\s*([^;]+);", RUST_ABI.read_text()):
        expr = m.group(2)
        for known, value in values.items():
            expr = re.sub(rf"\bOFF_{known}\b", str(value), expr)
        if not re.fullmatch(r"[\d\s+\-()]+", expr):
            raise AssertionError(f"unexpected Rust expression for OFF_{m.group(1)}: {m.group(2)}")
        values[m.group(1)] = int(eval(expr, {"__builtins__": {}}))
    return values


def cpp_asserts():
    asserts = {}
    for m in re.finditer(r"static_assert\(offsetof\(([\w:]+),\s*(\w+)\)\s*==\s*(\d+)U?\)", CPP_ASSERTS.read_text()):
        asserts[(m.group(1), m.group(2))] = int(m.group(3))
    return asserts


def memory_test_offsets():
    """MEM_* -> the offset TestMemoryTranslatorOffsets expects (its Expect lines)."""
    found = {}
    for m in re.finditer(r'MemoryFieldOffset\(\w+\{\}, memory\) == (\d+), "(MEM_[A-Z_]+):', CPP_MEMORY_TEST.read_text()):
        found[m.group(2)] = int(m.group(1))
    return found


class AotAbiOffsetsTest(unittest.TestCase):
    def test_rust_constants_match_cpp_asserts(self):
        rs, asserts = rust_offsets(), cpp_asserts()
        self.assertTrue(rs, "no OFF_* constants parsed from Rust abi.rs")
        for name, value in rs.items():
            if name in UNPINNED:
                continue
            self.assertIn(name, CPP_MAP, f"OFF_{name} has no C++ assert mapping: add one to CPP_MAP (and a static_assert)")
            type_name, member, add = CPP_MAP[name]
            self.assertIn((type_name, member), asserts, f"no static_assert(offsetof({type_name}, {member})) in {CPP_ASSERTS.name}")
            self.assertEqual(value, asserts[(type_name, member)] + add, f"OFF_{name}")
        for name in CPP_MAP:
            self.assertIn(name, rs, f"expected OFF_{name} in {RUST_ABI.name}")
        self.assertEqual(rs["STATE_PRESERVED_CPSR"], 72, "OFF_STATE_PRESERVED_CPSR (after R[15], Flags[4], GuestState*)")

    def test_memory_constants_match_the_host_test(self):
        rs, measured = rust_offsets(), memory_test_offsets()
        self.assertEqual(sorted(measured), sorted(MEMORY_TEST_PINNED), f"fields checked by {CPP_MEMORY_TEST.name}")
        for name, value in measured.items():
            self.assertEqual(rs[name], value, f"OFF_{name}: Rust {rs[name]}, host test expects {value}")
        for name in ("MEM_RANGE_GEN", "MEM_RANGE_GEN_BIAS", "MEM_VERSIONS_VALID", "MEM_FLAT_READ"):
            self.assertEqual(rs["MEM_REL_" + name[len("MEM_"):]], rs[name] - rs["MEM_FAST_GROUPS"], f"MEM_REL_ of {name}")


if __name__ == "__main__":
    unittest.main()
