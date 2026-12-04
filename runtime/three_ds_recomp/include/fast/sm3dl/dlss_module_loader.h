#pragma once

#include "sm3dl/dlss_module.h"
#include <string>

namespace Fast::Sm3dl {

// The separately licensed DLSS module (sm3dl/dlss_module.h): its shared
// library beside the runtime executable (or in its lib/ directory), loaded on
// first use and kept for the process lifetime. Null when the library is
// absent or does not implement this interface version; DLSS is then not
// offered and every other feature works.
[[nodiscard]] const Sm3dlDlssModule* DlssModule();
// Why DlssModule() is null (empty when it is not).
[[nodiscard]] const std::string& DlssModuleUnavailableReason();

} // namespace Fast::Sm3dl
