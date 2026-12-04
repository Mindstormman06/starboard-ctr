#include "sm3dl_native_a32_registry.h"

#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
#include "sm3dl_a32_generated.h"
#endif

namespace Sm3dlNativeGame {

const sm3dl::recomp::a32::Registry& Sm3dlNativeA32Registry() noexcept {
#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
    return sm3dl::recomp::GetA32GeneratedRegistry();
#else
    static constexpr sm3dl::recomp::a32::Registry emptyRegistry{};
    return emptyRegistry;
#endif
}

void ConfigureSm3dlNativeA32Candidates(
    std::span<const uint32_t> entryPoints) noexcept {
#if defined(SM3DL_NATIVE_GENERATED_TRUE_AOT)
    sm3dl::recomp::ConfigureA32GeneratedNativeCandidates(entryPoints);
#else
    static_cast<void>(entryPoints);
#endif
}

} // namespace Sm3dlNativeGame
