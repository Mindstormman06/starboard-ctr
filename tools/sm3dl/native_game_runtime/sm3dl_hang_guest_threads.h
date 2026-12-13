#pragma once

// Guest threads in a hang report (sm3dl_hang_watchdog.h): the registers each
// guest thread had when its last guest run returned (a run works on a copy
// of the state and ends at the latest at its block budget) and, for the
// current thread, 8 words of guest memory at each register that looks like
// an address.
//
// Reads plain memory and the flat read table only: no locks, no allocation,
// safe on the watchdog thread while the game thread is stuck. A thread
// created during the report could move the thread table; the game thread is
// stalled when a report is written, so that is not expected.
//
//   guest_thread id=0 status=running current r0=0x... ... r15=0x...
//   guest_mem r10 @0x4e8fac: 0x... (8 words; "-" for a page without reads)

#include "sm3dl_hang_watchdog.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Sm3dlNativeGame::HangWatch {

// `Process`: NativeA32Process (ThreadCount, ThreadState, ThreadStatus,
// CurrentThreadId, Memory().FlatReadEntries()). `TextSink`: Text or a test sink
// with Str, Dec, Hex and Char.
template <typename Process, typename TextSink>
void AppendGuestThreads(const Process& process, TextSink& text) {
    static constexpr const char* kStatus[] = {"empty", "ready", "running", "waiting", "terminated", "faulted"};
    constexpr size_t kStatusCount = sizeof(kStatus) / sizeof(kStatus[0]);
    const uintptr_t* table = process.Memory().FlatReadEntries();
    const uint32_t current = process.CurrentThreadId();
    const size_t count = process.ThreadCount();
    for (uint32_t id = 0U; id < count && id < 64U; ++id) {
        const auto* state = process.ThreadState(id);
        const auto status = static_cast<size_t>(process.ThreadStatus(id));
        if (state == nullptr || status == 0U) continue;  // an empty slot
        text.Str("guest_thread id=").Dec(id).Str(" status=").Str(status < kStatusCount ? kStatus[status] : "?");
        if (id == current) text.Str(" current");
        uint32_t registers[16] = {};
        for (size_t index = 0U; index < 16U; ++index) {
            registers[index] = state->r[index];
            text.Str(" r").Dec(index).Char('=').Hex(registers[index]);
        }
        text.Char('\n');
        if (id != current || table == nullptr) continue;
        uint8_t pointers[16] = {};
        const size_t pointerCount = SelectGuestPointerRegisters(registers, pointers);
        for (size_t index = 0U; index < pointerCount; ++index) {
            const uint32_t start = registers[pointers[index]] & ~3U;
            text.Str("guest_mem r").Dec(pointers[index]).Str(" @").Hex(start).Char(':');
            for (uint32_t word = 0U; word < 8U; ++word) {
                const uint32_t address = start + word * 4U;
                const uint64_t host = GuestHostAddress(table[address >> kGuestPageShift], address);
                if (host == 0U) {
                    text.Str(" -");
                    continue;
                }
                uint32_t value = 0;
                std::memcpy(&value, reinterpret_cast<const void*>(static_cast<uintptr_t>(host)), sizeof(value));
                text.Char(' ').Hex(value);
            }
            text.Char('\n');
        }
    }
}

} // namespace Sm3dlNativeGame::HangWatch
