#pragma once

#include <cstddef>
#include <cstdint>

namespace sm3dl::recomp::a32 {
struct PackedOp;
}

namespace Sm3dlNativeGame {

struct Sm3dlWholeAotFlow;
struct Sm3dlWholeAotFrame;
struct Sm3dlWholeAotContext;

inline constexpr uint32_t kSm3dlDirectAotPluginAbiV1 = 1U;

using Sm3dlDirectAotBlockExecutorV1 = void (*)(
    Sm3dlWholeAotFlow *output, Sm3dlWholeAotFrame *frame,
    Sm3dlWholeAotContext *context, uint32_t pc,
    const sm3dl::recomp::a32::PackedOp *operations, uint32_t operationCount);

using Sm3dlDirectAotFunctionV1 =
    void (*)(Sm3dlWholeAotFlow *output, Sm3dlWholeAotFrame *frame,
             Sm3dlWholeAotContext *context, uint32_t entryPc,
             Sm3dlDirectAotBlockExecutorV1 executeBlock);

struct Sm3dlDirectAotProgramV1 final {
  uint32_t AbiVersion = 0U;
  uint32_t StructSize = 0U;
  const uint32_t *DispatchPcs = nullptr;
  const uint32_t *DispatchFunctionIndices = nullptr;
  size_t DispatchCount = 0U;
  const Sm3dlDirectAotFunctionV1 *Functions = nullptr;
  size_t FunctionCount = 0U;
};

static_assert(sizeof(Sm3dlDirectAotProgramV1) == 48U);

using Sm3dlQueryDirectAotProgramV1 =
    const Sm3dlDirectAotProgramV1 *(*)(uint32_t requestedAbi);

extern "C" const Sm3dlDirectAotProgramV1 *
sm3dl_title_aot_query(uint32_t requestedAbi) noexcept;

} // namespace Sm3dlNativeGame
