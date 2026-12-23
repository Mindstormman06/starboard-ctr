#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Sm3dlNativeGame {

class NativeA32Memory;

// A CRO module the build translated (process manifest, process.cro_modules).
struct CtrCroModule {
    std::string Name;
    // First 32 bytes of the file (SHA-256 of its header).
    std::array<uint8_t, 32> Id{};
    // Where its code was translated to run, whatever address the title asks for.
    uint32_t Address = 0;
    uint32_t MappedSize = 0;
};

struct CtrCroLoadRequest {
    uint32_t Buffer = 0;
    uint32_t Address = 0;
    uint32_t Size = 0;
    uint32_t DataAddress = 0;
    uint32_t Zero = 0;
    uint32_t DataSize = 0;
    uint32_t BssAddress = 0;
    uint32_t BssSize = 0;
    bool AutoLink = false;
    uint32_t FixLevel = 0;
    // LoadCRO_New: relocations of .data go to the file's copy, which the title
    // copies over the segment afterwards.
    bool LinkFileData = false;
};

// The dynamic linker behind ldr:ro.
//
// Translated code is found by its guest PC, so a module's code and read-only
// data always live at CtrCroModule::Address. The title's own address holds the
// header, the tables and the initial .data; its segment table points the first
// two segments at the fixed address, so every pointer the title derives from
// the module (exports, vtables, return addresses) is a translated PC.
//
// The host keeps no state of its own besides the loaded CRS address: the
// module lists are in the guest headers, as on the console.
class CtrCroLoader {
  public:
    CtrCroLoader(NativeA32Memory& memory, std::span<const CtrCroModule> modules)
        : mMemory(memory), mModules(modules) {}

    // Each returns a CTR result code (0 = success).
    uint32_t Initialize(uint32_t* loadedCrs, uint32_t buffer, uint32_t size, uint32_t address);
    uint32_t Load(uint32_t crs, const CtrCroLoadRequest& request, uint32_t* fixedSize);
    uint32_t Unload(uint32_t crs, uint32_t address, uint32_t buffer);
    uint32_t Link(uint32_t crs, uint32_t address);
    uint32_t Unlink(uint32_t crs, uint32_t address);
    uint32_t Shutdown(uint32_t* loadedCrs, uint32_t buffer);

    // Name in the header of the module at `address` ("?" when unreadable).
    std::string ModuleName(uint32_t address) const;

  private:
    NativeA32Memory& mMemory;
    std::span<const CtrCroModule> mModules;
};

} // namespace Sm3dlNativeGame
