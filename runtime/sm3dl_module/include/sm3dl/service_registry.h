#ifndef SM3DL_SERVICE_REGISTRY_H
#define SM3DL_SERVICE_REGISTRY_H

#include "sm3dl/module_abi.h"

#include <cstdint>
#include <vector>

namespace sm3dl::module {

using HostServiceHandlerV1 = Sm3dlModuleStatusV1(SM3DL_ABI_CALL *)(
    void *serviceContext, std::uint32_t operation,
    Sm3dlReadOnlyBytesV1 request, Sm3dlMutableBytesV1 response,
    std::size_t *responseSize);

struct HostRuntimeCallbacksV1 {
  void *context = nullptr;
  Sm3dlLogFnV1 log = nullptr;
  Sm3dlMonotonicTimeFnV1 monotonicTimeNs = nullptr;
};

enum class ServiceRegistrationResult {
  Registered,
  InvalidArgument,
  DuplicateService,
  RegistrySealed,
};

class HostServiceRegistry final {
public:
  explicit HostServiceRegistry(HostRuntimeCallbacksV1 callbacks);

  HostServiceRegistry(const HostServiceRegistry &) = delete;
  HostServiceRegistry &operator=(const HostServiceRegistry &) = delete;

  ServiceRegistrationResult Register(std::uint32_t serviceId,
                                     HostServiceHandlerV1 handler,
                                     void *serviceContext);
  [[nodiscard]] bool Has(std::uint32_t serviceId) const;
  [[nodiscard]] bool IsSealed() const;

  Sm3dlHostApiV1 SealAndCreateHostApi();

private:
  struct Binding {
    std::uint32_t serviceId = 0;
    HostServiceHandlerV1 handler = nullptr;
    void *context = nullptr;
  };

  static void SM3DL_ABI_CALL LogThunk(void *hostContext,
                                         Sm3dlLogLevelV1 level,
                                         const char *message,
                                         std::size_t messageSize);
  static std::uint64_t SM3DL_ABI_CALL
  MonotonicTimeThunk(void *hostContext);
  static Sm3dlModuleStatusV1 SM3DL_ABI_CALL InvokeThunk(
      void *hostContext, std::uint32_t service, std::uint32_t operation,
      Sm3dlReadOnlyBytesV1 request, Sm3dlMutableBytesV1 response,
      std::size_t *responseSize);

  Sm3dlModuleStatusV1 Invoke(std::uint32_t service,
                               std::uint32_t operation,
                               Sm3dlReadOnlyBytesV1 request,
                               Sm3dlMutableBytesV1 response,
                               std::size_t *responseSize);

  HostRuntimeCallbacksV1 mCallbacks;
  std::vector<Binding> mBindings;
  bool mSealed = false;
};

} // namespace sm3dl::module

#endif
