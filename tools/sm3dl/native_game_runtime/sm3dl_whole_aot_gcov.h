#pragma once

// GCC profile-generate support for the whole-AOT shards
// (SM3DL_WHOLE_AOT_PROFILE_MODE=generate with GCC, see native_runtime.cmake).
//
// libgcov writes the .gcda files at normal process exit. A Switch homebrew
// closed from the HOME menu may never reach exit, so the frame loop also
// flushes periodically: __gcov_dump() merges the counters into the files
// (adding to what is there) and __gcov_reset() starts the next interval, so
// repeated flushes and the final exit-time write never double count.
//
// Without SM3DL_WHOLE_AOT_GCOV_GENERATE every function is an empty inline.

#if defined(SM3DL_WHOLE_AOT_GCOV_GENERATE)
#include <cerrno>
#include <cstdio>
#include <string>
#include <sys/stat.h>

extern "C" void __gcov_dump(void);
extern "C" void __gcov_reset(void);
#endif

#include <cstdint>

namespace Sm3dlNativeGame {

#if defined(SM3DL_WHOLE_AOT_GCOV_GENERATE)

#ifndef STARBOARD_SWITCH_ROOT_DIR
#define STARBOARD_SWITCH_ROOT_DIR "sdmc:/switch/sm3dl"
#endif

#ifndef SM3DL_WHOLE_AOT_GCOV_DIR
#define SM3DL_WHOLE_AOT_GCOV_DIR STARBOARD_SWITCH_ROOT_DIR "/pgo"
#endif

// Host frames between flushes (3 to 6 minutes of play); each flush stalls
// the game while a few hundred files are rewritten on the SD card.
inline constexpr uint64_t kSm3dlWholeAotGcovFlushFrames = 60U * 60U * 3U;

// Creates every directory of SM3DL_WHOLE_AOT_GCOV_DIR so libgcov can open
// its files directly.
inline void Sm3dlWholeAotGcovInitialize() {
    const std::string directory = SM3DL_WHOLE_AOT_GCOV_DIR;
    for (size_t slash = directory.find('/', 1); ; slash = directory.find('/', slash + 1)) {
        const std::string prefix = directory.substr(0, slash);
        if (!prefix.empty() && prefix.back() != ':' &&  // "sdmc:" is the device
            mkdir(prefix.c_str(), 0777) != 0 && errno != EEXIST) {
            std::fprintf(stderr, "gcov: cannot create %s\n", prefix.c_str());
        }
        if (slash == std::string::npos) {
            break;
        }
    }
}

inline void Sm3dlWholeAotGcovFlush() {
    __gcov_dump();
    __gcov_reset();
}

inline void Sm3dlWholeAotGcovFrame(uint64_t hostFrame) {
    if (hostFrame != 0U && hostFrame % kSm3dlWholeAotGcovFlushFrames == 0U) {
        Sm3dlWholeAotGcovFlush();
    }
}

#else

inline void Sm3dlWholeAotGcovInitialize() {
}

inline void Sm3dlWholeAotGcovFlush() {
}

inline void Sm3dlWholeAotGcovFrame(uint64_t) {
}

#endif

} // namespace Sm3dlNativeGame
