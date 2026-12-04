#ifndef SM3DL_PICA_SERVICE_CLIENT_H
#define SM3DL_PICA_SERVICE_CLIENT_H

#include "sm3dl/service_abi.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace sm3dl::module {

struct PicaSubmissionResultV1 {
  std::uint64_t submissionId = 0U;
  Sm3dlPicaSubmissionFlagsV1 flags = 0U;
};

// Module-side client for the public PICA host service. Requests own their
// payload for the duration of the ABI call; no title pointer crosses or is
// retained by the runtime boundary.
class PicaServiceClientV1 final {
public:
  explicit PicaServiceClientV1(const Sm3dlHostApiV1 *host);

  [[nodiscard]] bool IsAvailable() const noexcept;

  Sm3dlModuleStatusV1
  WriteRegisters(std::uint32_t base, std::span<const std::uint32_t> values,
                 std::span<const std::uint32_t> masks = {});
  Sm3dlModuleStatusV1
  SubmitGspCommand(std::uint64_t frameSequence, std::uint32_t control,
                   const std::array<std::uint32_t, 7> &parameters,
                   std::span<const std::uint32_t> commandWords,
                   PicaSubmissionResultV1 *result);
  Sm3dlModuleStatusV1
  SetFramebuffer(std::uint32_t screen, std::uint32_t activeBuffer,
                 std::uint32_t addressLeft, std::uint32_t addressRight,
                 std::uint32_t stride, std::uint32_t format,
                 std::uint32_t shownBuffer);
  Sm3dlModuleStatusV1 SetLcdForceBlack(bool forceBlack);
  Sm3dlModuleStatusV1 TakeInterrupts(std::vector<std::uint8_t> *interrupts);
  Sm3dlModuleStatusV1 Flush(std::uint64_t frameSequence,
                               std::uint64_t *completedSubmissionId);

private:
  Sm3dlModuleStatusV1 Invoke(std::uint32_t operation,
                                std::span<const std::uint8_t> request,
                                std::span<std::uint8_t> response,
                                std::size_t *responseSize) const;

  Sm3dlHostApiV1 mHost{};
  bool mAvailable = false;
};

} // namespace sm3dl::module

#endif
