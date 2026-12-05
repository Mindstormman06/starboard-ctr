#pragma once

#include <stdexcept>
#include <string>
#include <thread>

namespace Sm3dlNativeGame {

struct ExceptionSelfTestResult {
    bool MainOk = false;
    bool ThreadOk = false;
    int MainDtors = 0;
    int ThreadDtors = 0;

    bool Passed() const noexcept {
        return MainOk && ThreadOk && MainDtors == 2 && ThreadDtors == 2;
    }
};

namespace Detail {

struct ExceptionSelfTestGuard {
    int* Counter;
    ~ExceptionSelfTestGuard() { ++(*Counter); }
};

#if defined(__GNUC__) || defined(__clang__)
[[gnu::noinline]]
#endif
inline void ExceptionSelfTestThrowLeaf(const char* message) {
    throw std::runtime_error(message);
}

#if defined(__GNUC__) || defined(__clang__)
[[gnu::noinline]]
#endif
inline void ExceptionSelfTestThrowWithCleanup(int* dtors, const char* message) {
    ExceptionSelfTestGuard guard{dtors};
    ExceptionSelfTestThrowLeaf(message);
}

#if defined(__GNUC__) || defined(__clang__)
[[gnu::noinline]]
#endif
inline void ExceptionSelfTestRethrowWithCleanup(int* dtors, const char* message) {
    try {
        ExceptionSelfTestThrowWithCleanup(dtors, message);
    } catch (...) {
        ExceptionSelfTestGuard guard{dtors};
        throw;
    }
}

inline bool RunSingleExceptionSelfTest(const char* tag, int* dtors) noexcept {
    *dtors = 0;
    try {
        ExceptionSelfTestRethrowWithCleanup(dtors, tag);
        return false;
    } catch (const std::runtime_error& ex) {
        return std::string(ex.what()) == tag && *dtors == 2;
    } catch (...) {
        return false;
    }
}

}  // namespace Detail

// Exercises C++ exception unwinding (_Unwind_RaiseException, _Unwind_Resume,
// _Unwind_Resume_or_Rethrow, and RAII cleanup) once on the calling thread and
// once on a worker std::thread. Used by the Switch-only config/exception_selftest
// check (B46) and verified by host tests.
inline ExceptionSelfTestResult RunExceptionSelfTest() noexcept {
    ExceptionSelfTestResult result;
    result.MainOk = Detail::RunSingleExceptionSelfTest("main", &result.MainDtors);
    try {
        std::thread worker([&result] {
            result.ThreadOk = Detail::RunSingleExceptionSelfTest("worker", &result.ThreadDtors);
        });
        worker.join();
    } catch (...) {
        result.ThreadOk = false;
    }
    return result;
}

}  // namespace Sm3dlNativeGame
