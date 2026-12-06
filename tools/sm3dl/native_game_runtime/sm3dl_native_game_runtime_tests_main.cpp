#include <exception>
#include <iostream>

void RunNativeFrameRateTests();
void RunNativeA32SceneViewProbeTests();
void RunNativeA32TimingProbeTests();
void RunNativeTemporalEventLedgerTests();

int main() {
    try {
        RunNativeFrameRateTests();
        RunNativeA32SceneViewProbeTests();
        RunNativeA32TimingProbeTests();
        RunNativeTemporalEventLedgerTests();
        std::cout << "sm3dl native game runtime tests passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "sm3dl native game runtime tests failed: " << ex.what() << '\n';
        return 1;
    }
}
