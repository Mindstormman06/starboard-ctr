// Heap size of the NRO (CMake TRIAEVUM_SWITCH_HEAP_MB). libnx reads
// __nx_heap_size before main; it is a weak symbol there with the value 0,
// which means "all available memory". Only emulator test builds set it: the
// console build keeps libnx's default. (Under hbloader the loader's heap
// override wins over this value.)
#include <cstddef>

#if defined(TRIAEVUM_SWITCH_HEAP_MB) && TRIAEVUM_SWITCH_HEAP_MB > 0
extern "C" {
std::size_t __nx_heap_size = static_cast<std::size_t>(TRIAEVUM_SWITCH_HEAP_MB) * 1024U * 1024U;
}
#endif
