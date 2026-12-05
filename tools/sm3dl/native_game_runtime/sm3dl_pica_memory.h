#pragma once

#include "sm3dl_native_pica_submission.h"
#include "sm3dl/guest_memory_lease_pool.h"
#include "sm3dl/tam_metadata.h"

#include <optional>
#include <string>

namespace Sm3dlNativeGame {

std::optional<Sm3dlPicaPhysicalMemoryView>
BuildSm3dlSm3dlPicaPhysicalMemoryView(
    const sm3dl::module::TamModuleMetadataV1& metadata,
    sm3dl::module::GuestMemoryReadLeasePoolV1& leases,
    std::string* error = nullptr);

} // namespace Sm3dlNativeGame
