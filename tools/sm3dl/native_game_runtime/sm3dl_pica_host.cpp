#include "sm3dl_pica_host.h"

#include "sm3dl/service_abi.h"
#include "sm3dl_pica_memory.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace Sm3dlNativeGame {

struct Sm3dlSm3dlPicaHost::Impl {
    sm3dl::module::PicaScanoutStateV1 Scanout;
    std::unique_ptr<sm3dl::module::GuestMemoryReadLeasePoolV1> Leases;
    std::unique_ptr<Sm3dlNativePicaSubmissionQueue> Queue;
    Sm3dlNativePicaFrontend Frontend;
    std::unique_ptr<Sm3dlSm3dlPicaServiceBackend> Backend;
    std::unique_ptr<sm3dl::module::PicaHostServiceAdapterV1> Adapter;
    sm3dl::module::RuntimeSession* Session = nullptr;
};

namespace {

void SetError(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
}

Sm3dlSm3dlPicaHostCallbacks BindScanoutCallbacks(
    sm3dl::module::PicaScanoutStateV1& scanout,
    Sm3dlSm3dlPicaHostCallbacks callbacks) {
    auto framebufferObserver = std::move(callbacks.SetFramebuffer);
    callbacks.SetFramebuffer =
        [&scanout, observer = std::move(framebufferObserver)](
            const sm3dl::module::PicaFramebufferV1& framebuffer) {
            const Sm3dlModuleStatusV1 validation =
                sm3dl::module::PicaScanoutStateV1::ValidateFramebuffer(
                    framebuffer);
            if (validation != SM3DL_MODULE_OK_V1) {
                return validation;
            }
            if (observer) {
                const Sm3dlModuleStatusV1 status = observer(framebuffer);
                if (status != SM3DL_MODULE_OK_V1) {
                    return status;
                }
            }
            return scanout.SetFramebuffer(framebuffer);
        };

    auto forceBlackObserver = std::move(callbacks.SetLcdForceBlack);
    callbacks.SetLcdForceBlack =
        [&scanout, observer = std::move(forceBlackObserver)](bool forceBlack) {
            if (observer) {
                const Sm3dlModuleStatusV1 status = observer(forceBlack);
                if (status != SM3DL_MODULE_OK_V1) {
                    return status;
                }
            }
            return scanout.SetLcdForceBlack(forceBlack);
        };
    return callbacks;
}

} // namespace

std::unique_ptr<Sm3dlSm3dlPicaHost> Sm3dlSm3dlPicaHost::Create(
    sm3dl::module::RuntimeSession& session,
    Sm3dlSm3dlPicaHostCallbacks callbacks,
    bool deferGpuBackedDisplayTransfers, std::string* error) {
    if (!session.IsLoaded() || session.IsRunning() ||
        session.Metadata() == nullptr) {
        SetError(error,
                 "Sm3dl PICA host requires a loaded, uninitialized session");
        return nullptr;
    }
    auto host = Create(
        *session.Metadata(),
        [&session](const Sm3dlGuestMemoryMapRequestV1& request,
                   Sm3dlGuestMemoryViewV1* view) {
            return session.MapGuestMemory(request, view);
        },
        [&session](std::uint64_t token, std::uint32_t flags) {
            return session.UnmapGuestMemory(token, flags);
        },
        std::move(callbacks), deferGpuBackedDisplayTransfers, error);
    if (host != nullptr) {
        host->mImpl->Session = &session;
    }
    return host;
}

std::unique_ptr<Sm3dlSm3dlPicaHost> Sm3dlSm3dlPicaHost::Create(
    const sm3dl::module::TamModuleMetadataV1& metadata,
    sm3dl::module::GuestMemoryReadLeasePoolV1::MapFunction map,
    sm3dl::module::GuestMemoryReadLeasePoolV1::UnmapFunction unmap,
    Sm3dlSm3dlPicaHostCallbacks callbacks,
    bool deferGpuBackedDisplayTransfers, std::string* error) {
    const bool requiresPica = std::any_of(
        metadata.requiredServices.begin(), metadata.requiredServices.end(),
        [](const auto& service) {
            return service.id == SM3DL_SERVICE_PICA_V1;
        });
    if (!requiresPica || !map || !unmap) {
        SetError(error,
                 "Sm3dl PICA host requires its declared service and memory API");
        return nullptr;
    }
    if (callbacks.BeginSubmissionMemoryAccess ||
        callbacks.EndSubmissionMemoryAccess) {
        SetError(error, "Sm3dl PICA host owns submission memory scopes");
        return nullptr;
    }
    auto impl = std::make_unique<Impl>();
    impl->Leases =
        std::make_unique<sm3dl::module::GuestMemoryReadLeasePoolV1>(
            std::move(map), std::move(unmap));
    auto memory = BuildSm3dlSm3dlPicaPhysicalMemoryView(
        metadata, *impl->Leases, error);
    if (!memory.has_value()) {
        return nullptr;
    }
    impl->Queue = std::make_unique<Sm3dlNativePicaSubmissionQueue>(
        std::move(*memory), deferGpuBackedDisplayTransfers);
    impl->Frontend.SetPacketSink(impl->Queue.get());
    auto* const leases = impl->Leases.get();
    callbacks.BeginSubmissionMemoryAccess = [leases]() {
        return leases->ReleaseAll();
    };
    callbacks.EndSubmissionMemoryAccess = [leases]() {
        return leases->ReleaseAll();
    };
    callbacks = BindScanoutCallbacks(impl->Scanout, std::move(callbacks));
    impl->Backend = std::make_unique<Sm3dlSm3dlPicaServiceBackend>(
        impl->Frontend, std::move(callbacks));
    impl->Adapter =
        std::make_unique<sm3dl::module::PicaHostServiceAdapterV1>(
            *impl->Backend);
    if (error != nullptr) {
        error->clear();
    }
    return std::unique_ptr<Sm3dlSm3dlPicaHost>(
        new Sm3dlSm3dlPicaHost(std::move(impl)));
}

Sm3dlSm3dlPicaHost::Sm3dlSm3dlPicaHost(std::unique_ptr<Impl> impl)
    : mImpl(std::move(impl)) {}

Sm3dlSm3dlPicaHost::~Sm3dlSm3dlPicaHost() {
    if (mImpl != nullptr) {
        mImpl->Frontend.SetPacketSink(nullptr);
        mImpl->Leases->ReleaseAll();
    }
}

sm3dl::module::ServiceRegistrationResult
Sm3dlSm3dlPicaHost::Register(
    sm3dl::module::RuntimeSession& session) {
    if (mImpl->Session != nullptr && mImpl->Session != &session) {
        return sm3dl::module::ServiceRegistrationResult::InvalidArgument;
    }
    return session.RegisterService(
        SM3DL_SERVICE_PICA_V1,
        sm3dl::module::PicaHostServiceAdapterV1::Invoke,
        mImpl->Adapter.get());
}

Sm3dlModuleStatusV1 Sm3dlSm3dlPicaHost::Invoke(
    std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
    Sm3dlMutableBytesV1 response, std::size_t* responseSize) {
    return sm3dl::module::PicaHostServiceAdapterV1::Invoke(
        mImpl->Adapter.get(), operation, request, response, responseSize);
}

Sm3dlNativePicaFrontend& Sm3dlSm3dlPicaHost::Frontend() noexcept {
    return mImpl->Frontend;
}

Sm3dlNativePicaSubmissionQueue& Sm3dlSm3dlPicaHost::Queue() noexcept {
    return *mImpl->Queue;
}

Sm3dlPicaSubmissionBatch Sm3dlSm3dlPicaHost::TakePendingBatch() {
    return mImpl->Queue->TakePendingBatch();
}

void Sm3dlSm3dlPicaHost::PublishCompletedInterrupt(
    Sm3dlPicaInterruptId interrupt) {
    mImpl->Backend->PublishCompletedInterrupt(interrupt);
}

const sm3dl::module::PicaScanoutStateV1&
Sm3dlSm3dlPicaHost::Scanout() const noexcept {
    return mImpl->Scanout;
}

} // namespace Sm3dlNativeGame
