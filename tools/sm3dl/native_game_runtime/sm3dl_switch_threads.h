#pragma once

// Switch thread placement (sm3dl_switch_threads.cpp; policy in
// sm3dl_switch_thread_layout.h). Every pthread starts as a service thread
// (priority 0x3B, cores 1|2, in the default layout); the ones that matter request
// their role at their start: render thread, PICA plan worker and host audio
// (the SDL audio thread is recognized by its TIME_CRITICAL request).
//
// Off the Switch everything here is a no-op.

#include "sm3dl_switch_thread_layout.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace Sm3dlNativeGame {

#if defined(__SWITCH__)
// Applies the active layout's priority and core mask for `role` to the
// calling thread and names it in the per-thread perf summary.
void PlaceSwitchThread(SwitchThreadRole role);
// Records the core the calling thread runs on now (render/plan loops call it
// once per command or batch): shows where a floating thread actually ran.
void NoteSwitchThreadCore();
// The layout read from config/thread_layout (once; fixed when absent).
SwitchThreadLayoutConfig ActiveSwitchThreadLayout();
// " threads: layout=fixed game=cpu%@cores ..." for logs/perf.txt: CPU share
// of each registered thread since the previous call and, for threads that
// note their core, the cores they were seen on.
std::string SwitchThreadPerfSummary();
// Updates the registered PicaPlan worker thread's core mask at runtime when
// the comparison cycle toggles `plan0`.
void ApplySwitchPicaPlanAbToggle(bool toggled);
// Hang watchdog: handles and roles of the registered threads, without
// blocking (try_lock; 0 if the registry is busy) and without allocating.
size_t SnapshotSwitchThreads(uint32_t* handles, SwitchThreadRole* roles, size_t capacity) noexcept;
#else
inline void PlaceSwitchThread(SwitchThreadRole) {}
inline void NoteSwitchThreadCore() {}
inline SwitchThreadLayoutConfig ActiveSwitchThreadLayout() { return {}; }
inline std::string SwitchThreadPerfSummary() { return {}; }
inline void ApplySwitchPicaPlanAbToggle(bool) {}
#endif

} // namespace Sm3dlNativeGame
