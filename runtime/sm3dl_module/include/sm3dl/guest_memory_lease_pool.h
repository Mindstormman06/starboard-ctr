#ifndef SM3DL_GUEST_MEMORY_LEASE_POOL_H
#define SM3DL_GUEST_MEMORY_LEASE_POOL_H

#include "sm3dl/module_abi.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace sm3dl::module {

class RuntimeSession;

class GuestMemoryReadLeasePoolV1 final {
public:
  using MapFunction = std::function<Sm3dlModuleStatusV1(
      const Sm3dlGuestMemoryMapRequestV1 &, Sm3dlGuestMemoryViewV1 *)>;
  using UnmapFunction =
      std::function<Sm3dlModuleStatusV1(std::uint64_t, std::uint32_t)>;

  explicit GuestMemoryReadLeasePoolV1(RuntimeSession &session);
  GuestMemoryReadLeasePoolV1(MapFunction map, UnmapFunction unmap);
  ~GuestMemoryReadLeasePoolV1();

  GuestMemoryReadLeasePoolV1(const GuestMemoryReadLeasePoolV1 &) = delete;
  GuestMemoryReadLeasePoolV1 &
  operator=(const GuestMemoryReadLeasePoolV1 &) = delete;

  std::span<const std::uint8_t> Read(std::uint32_t guestAddress,
                                     std::size_t byteCount);
  [[nodiscard]] std::optional<std::uint64_t>
  ContentVersion(std::uint32_t guestAddress, std::size_t byteCount) const;
  Sm3dlModuleStatusV1 ReleaseAll();

  [[nodiscard]] std::size_t ActiveLeaseCount() const noexcept;
  [[nodiscard]] Sm3dlModuleStatusV1 LastStatus() const noexcept;

private:
  struct Lease {
    std::uint32_t guestAddress = 0U;
    std::uint32_t byteCount = 0U;
    Sm3dlGuestMemoryViewV1 view{};
  };

  MapFunction mMap;
  UnmapFunction mUnmap;
  std::vector<Lease> mLeases;
  Sm3dlModuleStatusV1 mLastStatus = SM3DL_MODULE_OK_V1;
};

} // namespace sm3dl::module

#endif
