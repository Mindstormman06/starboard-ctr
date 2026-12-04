#ifndef SM3DL_INPUT_SERVICE_ADAPTER_H
#define SM3DL_INPUT_SERVICE_ADAPTER_H

#include "sm3dl/input_service.h"

#include <cstddef>
#include <cstdint>

namespace sm3dl::module {

class InputServiceBackendV1 {
public:
  virtual ~InputServiceBackendV1() = default;

  virtual Sm3dlModuleStatusV1 ReadState(std::uint32_t playerIndex,
                                           InputStateV1 *state) = 0;
};

class InputHostServiceAdapterV1 final {
public:
  explicit InputHostServiceAdapterV1(InputServiceBackendV1 &backend);

  static Sm3dlModuleStatusV1 SM3DL_ABI_CALL Invoke(
      void *context, std::uint32_t operation, Sm3dlReadOnlyBytesV1 request,
      Sm3dlMutableBytesV1 response, std::size_t *responseSize);

private:
  Sm3dlModuleStatusV1 Dispatch(std::uint32_t operation,
                                  Sm3dlReadOnlyBytesV1 request,
                                  Sm3dlMutableBytesV1 response,
                                  std::size_t *responseSize);

  InputServiceBackendV1 &mBackend;
};

} // namespace sm3dl::module

#endif
