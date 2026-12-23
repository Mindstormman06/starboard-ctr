// CTR host services: the ldr:ro session (CRO modules, ctr_cro_loader.h).
#include "sm3dl_native_a32_ctr_host_internal.h"

#include <array>
#include <cstdio>

namespace Sm3dlNativeGame {

NativeA32HostResult NativeA32CtrHostServices::HandleLdrRoRequest(
    sm3dl::recomp::a32::GuestState& state, NativeA32Memory& memory,
    uint32_t commandBuffer, NativeA32CtrSvcEvent event) {
    CtrCroLoader loader(memory, mConfig.CroModules);
    const uint32_t request = event.Detail;
    std::array<uint32_t, 11> arguments{};
    const uint32_t count = std::min<uint32_t>((request >> 6U) & 0x3FU, arguments.size());
    for (uint32_t index = 0; index < count; ++index) {
        if (!memory.Read32(commandBuffer + 4U + index * 4U, &arguments[index])) {
            mSvcEvents.push_back(std::move(event));
            return {NativeA32HostAction::Wait};
        }
    }
    const auto answer = [&](std::string name, uint32_t result, std::optional<uint32_t> value) {
        const uint32_t header = (request & 0xFFFF0000U) | (value.has_value() ? 0x80U : 0x40U);
        event.Name += ":" + name;
        if (memory.Write32(commandBuffer, header) && memory.Write32(commandBuffer + 4U, result) &&
            (!value.has_value() || memory.Write32(commandBuffer + 8U, *value))) {
            state.r[0] = kResultSuccess;
            event.Handled = true;
        }
        if (result != kResultSuccess) {
            std::fprintf(stderr, "[ctr-host] ldr:ro %s failed: 0x%08x\n", name.c_str(), result);
        }
        const bool handled = event.Handled;
        mSvcEvents.push_back(std::move(event));
        return NativeA32HostResult{handled ? NativeA32HostAction::Resume
                                           : NativeA32HostAction::Wait};
    };

    switch (request) {
    case 0x000100C2U:
        return answer("Initialize",
                      loader.Initialize(&mLoadedCrs, arguments[0], arguments[1], arguments[2]),
                      std::nullopt);
    // The registration hashes: modules are matched by their header instead.
    case 0x00020082U: return answer("LoadCRR", kResultSuccess, std::nullopt);
    case 0x00030042U: return answer("UnloadCRR", kResultSuccess, std::nullopt);
    case 0x000402C2U:
    case 0x000902C2U: {
        const CtrCroLoadRequest load{
            arguments[0], arguments[1], arguments[2], arguments[3],
            arguments[4], arguments[5], arguments[6], arguments[7],
            (arguments[8] & 0xFFU) != 0U, arguments[9], request == 0x000902C2U};
        uint32_t fixedSize = 0;
        const uint32_t result = loader.Load(mLoadedCrs, load, &fixedSize);
        return answer("LoadCRO:" + (result == kResultSuccess ? loader.ModuleName(load.Address)
                                                             : std::string("?")),
                      result, fixedSize);
    }
    case 0x000500C2U: {
        const std::string name = loader.ModuleName(arguments[0]);
        return answer("UnloadCRO:" + name,
                      loader.Unload(mLoadedCrs, arguments[0], arguments[2]), std::nullopt);
    }
    case 0x00060042U:
        return answer("LinkCRO:" + loader.ModuleName(arguments[0]),
                      loader.Link(mLoadedCrs, arguments[0]), std::nullopt);
    case 0x00070042U:
        return answer("UnlinkCRO:" + loader.ModuleName(arguments[0]),
                      loader.Unlink(mLoadedCrs, arguments[0]), std::nullopt);
    case 0x00080042U:
        return answer("Shutdown", loader.Shutdown(&mLoadedCrs, arguments[0]), std::nullopt);
    default:
        mSvcEvents.push_back(std::move(event));
        return {NativeA32HostAction::Wait};
    }
}

} // namespace Sm3dlNativeGame
