#pragma once

#include <cstdint>
#include <string>

namespace Sm3dlNativeGame {

class NativeA32Process;

enum class Sm3dlGameModuleUiProfile : std::uint8_t {
  Native = 0U,
  TopScreen = 1U,
};

inline constexpr Sm3dlGameModuleUiProfile kDefaultSm3dlGameModuleUiProfile =
    Sm3dlGameModuleUiProfile::TopScreen;

struct Sm3dlGameModuleUiProfileStats {
  std::uint32_t LayoutContractsChecked = 0U;
  std::uint32_t LayoutWordsWritten = 0U;
  std::uint32_t LayoutWordsChanged = 0U;
  std::uint32_t RuntimeStreamsRebound = 0U;
  std::uint32_t RuntimeQuadsRebound = 0U;
};

// Title-owned adapter for UI behavior reconstructed from TopScreen. The
// common 3DS runtime and renderer remain unaware of SM3DL guest addresses.
class Sm3dlGameModuleUiProfileRuntime final {
public:
  explicit Sm3dlGameModuleUiProfileRuntime(
      Sm3dlGameModuleUiProfile profile = kDefaultSm3dlGameModuleUiProfile)
      : mProfile(profile) {}

  [[nodiscard]] bool ApplyAfterMount(NativeA32Process &process,
                                     std::string *error = nullptr);
  [[nodiscard]] Sm3dlGameModuleUiProfile Profile() const noexcept;
  [[nodiscard]] const Sm3dlGameModuleUiProfileStats &Stats() const noexcept;

private:
  Sm3dlGameModuleUiProfile mProfile;
  Sm3dlGameModuleUiProfileStats mStats;
};

} // namespace Sm3dlNativeGame
