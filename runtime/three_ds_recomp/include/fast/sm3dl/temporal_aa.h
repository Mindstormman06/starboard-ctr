#pragma once

#include <string>

namespace Fast::Sm3dl {

[[nodiscard]] float TemporalHistoryWeight(float configuredWeight,
                                          float disocclusion,
                                          float reactive,
                                          bool historyValid);
[[nodiscard]] std::string BuildTemporalAaComputeShader();

} // namespace Fast::Sm3dl
