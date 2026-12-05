// exctest (B46): dump-free Switch probe that verifies a thrown and caught C++
// exception survives on the main thread and on a std::thread, including RAII
// destructor cleanup (_Unwind_Resume) and rethrow (_Unwind_Resume_or_Rethrow).
//
// Each step writes one line to sdmc:/exctest.txt and closes the file so lines
// survive an emulator abort.
//
// Build both the unpatched and patched NROs with port/exctest/build.sh.
// __nx_heap_size is capped at 64 MiB because Ryujinx zero-fills the entire
// ~3.7 GiB default heap before main() begins (which made earlier runs with
// default heap size appear to write nothing before timing out).
#include <switch.h>
#include <cstddef>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>

extern "C" {
std::size_t __nx_heap_size = 64ULL * 1024ULL * 1024ULL;
}

namespace {

void Line(const char* text) {
    if (FILE* f = std::fopen("sdmc:/exctest.txt", "a")) {
        std::fprintf(f, "%s\n", text);
        std::fclose(f);
    }
}

struct Guard {
    int* counter;
    ~Guard() { ++(*counter); }
};

[[gnu::noinline]] void Thrower(int value) {
    if (value > 0) throw std::runtime_error("test " + std::to_string(value));
}

[[gnu::noinline]] void ThrowThroughCleanup(int* dtors, int value) {
    Guard guard{dtors};
    Thrower(value);
}

[[gnu::noinline]] void RethrowThroughCleanup(int* dtors, int value) {
    try {
        ThrowThroughCleanup(dtors, value);
    } catch (...) {
        Guard guard{dtors};
        throw;
    }
}

}  // namespace

int main(int, char**) {
    std::remove("sdmc:/exctest.txt");
    Line("start");
    int mainDtors = 0;
    try {
        RethrowThroughCleanup(&mainDtors, 1);
        Line("main: no throw?");
    } catch (const std::exception& e) {
        Line((std::string("main: caught ") + e.what() + " dtors=" + std::to_string(mainDtors)).c_str());
    }
    int threadDtors = 0;
    std::thread worker([&threadDtors] {
        try {
            RethrowThroughCleanup(&threadDtors, 2);
            Line("thread: no throw?");
        } catch (const std::exception& e) {
            Line((std::string("thread: caught ") + e.what() + " dtors=" + std::to_string(threadDtors)).c_str());
        }
    });
    worker.join();
    Line("done");
    for (int i = 0; i < 300 && appletMainLoop(); ++i) svcSleepThread(10000000ULL);
    return 0;
}
