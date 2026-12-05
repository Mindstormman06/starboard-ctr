#pragma once

#include "sm3dl_native_pica_submission.h"
#include "sm3dl/guest_memory_lease_pool.h"
#include "sm3dl/pica_scanout_state.h"
#include "sm3dl/runtime_session.h"
#include "sm3dl_pica_service.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace Sm3dlNativeGame {

class Sm3dlSm3dlPicaHost final {
  public:
    static std::unique_ptr<Sm3dlSm3dlPicaHost> Create(
        sm3dl::module::RuntimeSession& session,
        Sm3dlSm3dlPicaHostCallbacks callbacks = {},
        bool deferGpuBackedDisplayTransfers = true,
        std::string* error = nullptr);
    static std::unique_ptr<Sm3dlSm3dlPicaHost> Create(
        const sm3dl::module::TamModuleMetadataV1& metadata,
        sm3dl::module::GuestMemoryReadLeasePoolV1::MapFunction map,
        sm3dl::module::GuestMemoryReadLeasePoolV1::UnmapFunction unmap,
        Sm3dlSm3dlPicaHostCallbacks callbacks = {},
        bool deferGpuBackedDisplayTransfers = true,
        std::string* error = nullptr);

    ~Sm3dlSm3dlPicaHost();
    Sm3dlSm3dlPicaHost(const Sm3dlSm3dlPicaHost&) = delete;
    Sm3dlSm3dlPicaHost& operator=(const Sm3dlSm3dlPicaHost&) = delete;

    sm3dl::module::ServiceRegistrationResult Register(
        sm3dl::module::RuntimeSession& session);
    Sm3dlModuleStatusV1 Invoke(
        std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
        Sm3dlMutableBytesV1 response, std::size_t* responseSize);

    Sm3dlNativePicaFrontend& Frontend() noexcept;
    Sm3dlNativePicaSubmissionQueue& Queue() noexcept;
    Sm3dlPicaSubmissionBatch TakePendingBatch();
    void PublishCompletedInterrupt(Sm3dlPicaInterruptId interrupt);
    const sm3dl::module::PicaScanoutStateV1& Scanout() const noexcept;

  private:
    struct Impl;
    explicit Sm3dlSm3dlPicaHost(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> mImpl;
};

} // namespace Sm3dlNativeGame
