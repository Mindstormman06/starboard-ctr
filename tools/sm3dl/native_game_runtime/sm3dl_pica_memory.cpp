#include "sm3dl_pica_memory.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace Sm3dlNativeGame {

std::optional<Sm3dlPicaPhysicalMemoryView>
BuildSm3dlSm3dlPicaPhysicalMemoryView(
    const sm3dl::module::TamModuleMetadataV1& metadata,
    sm3dl::module::GuestMemoryReadLeasePoolV1& leases,
    std::string* error) {
    if (metadata.physicalMemoryRegions.empty()) {
        if (error != nullptr) {
            *error = "Sm3dl module has no physical memory regions";
        }
        return std::nullopt;
    }
    std::vector<Sm3dlPicaPhysicalMemoryRegion> regions;
    regions.reserve(metadata.physicalMemoryRegions.size());
    for (const auto& region : metadata.physicalMemoryRegions) {
        regions.push_back({region.physicalBase, region.guestBase,
                           region.byteCount});
    }
    if (error != nullptr) {
        error->clear();
    }
    return Sm3dlPicaPhysicalMemoryView(
        std::move(regions),
        [&leases](std::uint32_t guestAddress, std::size_t byteCount) {
            return leases.Read(guestAddress, byteCount);
        },
        [&leases](std::uint32_t guestAddress, std::size_t byteCount) {
            return leases.ContentVersion(guestAddress, byteCount);
        });
}

} // namespace Sm3dlNativeGame
