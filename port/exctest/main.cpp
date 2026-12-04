// Laptop 2026-12-04 (B46): in the laptop's Ryujinx this program wrote no sdmc:/exctest.txt at all;
// build line as port/dk3test/run.sh (plain devkitA64 flags, -lnx).
// exctest: does a thrown and caught C++ exception survive on the Switch build's toolchain?
// Each step writes one line to sdmc:/exctest.txt and flushes it.
#include <switch.h>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>
static FILE* gOut = nullptr;
static void Line(const char* text) { if (FILE* f = std::fopen("sdmc:/exctest.txt", "a")) { std::fprintf(f, "%s\n", text); std::fclose(f); } }
[[gnu::noinline]] static void Thrower(int value) {
    if (value > 0) throw std::runtime_error("test " + std::to_string(value));
}
int main(int, char**) {
    std::remove("sdmc:/exctest.txt");
    Line("start");
    try { Thrower(1); Line("main: no throw?"); }
    catch (const std::exception& e) { Line((std::string("main: caught ") + e.what()).c_str()); }
    std::thread worker([] {
        try { Thrower(2); }
        catch (const std::exception& e) { Line((std::string("thread: caught ") + e.what()).c_str()); }
    });
    worker.join();
    Line("done");
    for (int i = 0; i < 300 && appletMainLoop(); ++i) svcSleepThread(10000000ULL);
    return 0;
}
