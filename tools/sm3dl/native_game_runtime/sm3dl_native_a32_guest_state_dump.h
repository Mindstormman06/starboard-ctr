#pragma once

// Periodic dump of the guest state to stderr, to find out what each thread is
// waiting on when a game "hangs" (frozen screen, no error).
//
// Enabled by SM3DL_GUEST_STATE_DUMP=<N> (every N VBlanks; 0, empty or invalid
// text = off). Each dump prints:
//
//   SM3DL_GUEST_STATE vblank=V ticks=T svc_total=S svc_delta=D pad=0x...
//       threads=N ipc_counts=on gsp_shared=0x... (0 = GSP not mapped yet)
//   SM3DL_GUEST_THREAD vblank=V id=I status=waiting prio=0x.. pc=0x.. lr=0x..
//       sp=0x.. last_svc_pc=0x.. last_svc="WaitSynchronizationN:any:..."
//   SM3DL_GUEST_IPC vblank=V delta=D total=T name="SendSyncRequest:..."
//   SM3DL_GUEST_MEM vblank=V addr=0x... words=0x........ 0x........ ...
//
// The MEM lines come from SM3DL_GUEST_STATE_MEM=<hex>:<hex>[,<hex>:<hex>]
// (address:size in bytes, up to 0x100 per range; 32-bit words).
//
// The IPC lines carry only the commands that changed since the previous dump
// and require the per-name count in the host
// (NativeA32CtrHostConfig::CollectIpcNameCounts or ProfileRuntime); without
// it the header says ipc_counts=off.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {

class NativeA32Process;
class NativeA32CtrHostServices;

std::optional<uint32_t> ParseGuestStateDumpInterval(const char *text);

// A line of config/guest_state_dump without the spaces and line ends around it
// ("60\r\n" from a Windows editor is "60").
void TrimGuestStateDumpLine(std::string &line);

struct GuestMemoryRange {
    uint32_t Address = 0;
    uint32_t Size = 0;
};

// "41cfa0:40,41d218:4" -> ranges; empty or any invalid item = none.
std::vector<GuestMemoryRange> ParseGuestMemoryRanges(const char *text);

class GuestStateDumper final {
  public:
    explicit GuestStateDumper(uint32_t intervalVblanks)
        : mInterval(intervalVblanks) {}

    void SetMemoryRanges(std::vector<GuestMemoryRange> ranges) {
        mMemoryRanges = std::move(ranges);
    }

    bool Due(uint64_t vblank) const noexcept {
        return mInterval != 0U && vblank != 0U && vblank % mInterval == 0U;
    }

    // One call = one dump; keeps the counts for the next delta.
    std::string Format(const NativeA32Process &process,
                       const NativeA32CtrHostServices &host, uint64_t vblank,
                       uint32_t padButtons);

  private:
    uint32_t mInterval = 0;
    uint64_t mLastSvcTotal = 0;
    std::map<std::string, uint64_t> mLastIpcCounts;
    std::vector<GuestMemoryRange> mMemoryRanges;
};

} // namespace Sm3dlNativeGame
