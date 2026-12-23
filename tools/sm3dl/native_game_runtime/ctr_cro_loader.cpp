// CRO linking after Azahar's cro_helper.cpp and ldr_ro.cpp (GPL-2.0-or-later),
// with code and read-only data at a fixed address per module (ctr_cro_loader.h).
#include "ctr_cro_loader.h"

#include "sm3dl_native_a32_memory.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <stdexcept>

namespace Sm3dlNativeGame {

namespace {

constexpr uint32_t kPage = 0x1000U;
constexpr uint32_t kHeaderSize = 0x138U;
constexpr uint32_t kProcessImageBegin = 0x00100000U;
constexpr uint32_t kProcessImageEnd = 0x04000000U;
constexpr uint32_t kMagicCro = 0x304F5243U;   // CRO0
constexpr uint32_t kMagicFixed = 0x44584946U; // FIXD

constexpr uint32_t kSuccess = 0U;
constexpr uint32_t kAlreadyInitialized = 0xD9612FF9U;
constexpr uint32_t kNotInitialized = 0xD9612FF8U;
constexpr uint32_t kBufferTooSmall = 0xE0E12C1FU;
constexpr uint32_t kMisalignedAddress = 0xD9012FF1U;
constexpr uint32_t kMisalignedSize = 0xD9012FF2U;
constexpr uint32_t kIllegalAddress = 0xE1612C0FU;
constexpr uint32_t kInvalidMemoryState = 0xD8A12C08U;
constexpr uint32_t kNotLoaded = 0xD8A12C0DU;
constexpr uint32_t kZeroNotZero = 0xE1612C1DU;

// Header words.
enum Field : uint32_t {
    kMagic = 0x80, kNameOffset = 0x84, kNext = 0x88, kPrevious = 0x8C,
    kFileSize = 0x90, kBssSize = 0x94, kFixedSize = 0x98, kOnUnresolved = 0xAC,
    kCode = 0xB0, kData = 0xB8, kModuleName = 0xC0, kSegments = 0xC8,
    kNamedExports = 0xD0, kIndexedExports = 0xD8, kExportStrings = 0xE0,
    kExportTree = 0xE8, kImportModules = 0xF0, kExternalRelocations = 0xF8,
    kNamedImports = 0x100, kIndexedImports = 0x108, kAnonymousImports = 0x110,
    kImportStrings = 0x118, kStaticAnonymous = 0x120, kInternalRelocations = 0x128,
    kStaticRelocations = 0x130,
};

// Entry sizes of the (offset, count) pairs from kCode to kStaticRelocations.
constexpr std::array<uint32_t, 17> kEntrySizes{1, 1, 1, 12, 8, 4, 1, 8, 20, 12, 8, 8, 8, 1, 8, 12, 12};
// First header field each fix level (0-3) drops.
constexpr std::array<uint32_t, 4> kFixBarriers{0x138, kStaticAnonymous, kExternalRelocations, kNamedExports};

enum SegmentType : uint32_t { kSegmentCode = 0, kSegmentRo = 1, kSegmentData = 2, kSegmentBss = 3 };

struct Failure {
    uint32_t Result;
};

constexpr uint32_t FormatError(uint32_t description) {
    // Permanent, wrong argument, module RO.
    return 0xD9012C00U | description;
}

struct Segment {
    uint32_t Offset, Size, Type;
};

struct Relocation {
    uint32_t Target;
    uint8_t Type;
    uint8_t BatchEndOrSymbolSegment;
    uint8_t Resolved;
    uint32_t Addend;
};

// Guest memory for the linker: writes reach regions the guest may only read,
// and any failed access ends the request.
class Guest {
  public:
    explicit Guest(NativeA32Memory& memory) : mMemory(memory) {}

    uint32_t Read32(uint32_t address) const {
        uint32_t value = 0;
        if (!mMemory.Read32(address, &value)) throw Failure{kInvalidMemoryState};
        return value;
    }
    void Write32(uint32_t address, uint32_t value) {
        const std::array<uint8_t, 4> bytes{
            static_cast<uint8_t>(value), static_cast<uint8_t>(value >> 8U),
            static_cast<uint8_t>(value >> 16U), static_cast<uint8_t>(value >> 24U)};
        if (!mMemory.WriteHostBytes(address, bytes)) throw Failure{kInvalidMemoryState};
    }
    void Write8(uint32_t address, uint8_t value) {
        if (!mMemory.WriteHostBytes(address, {&value, 1U})) throw Failure{kInvalidMemoryState};
    }
    uint8_t Read8(uint32_t address) const {
        uint8_t value = 0;
        if (!mMemory.Read8(address, &value)) throw Failure{kInvalidMemoryState};
        return value;
    }
    // Page by page: neither side has to be one region.
    void Copy(uint32_t target, uint32_t source, uint32_t size) {
        std::array<uint8_t, kPage> page{};
        for (uint32_t done = 0; done < size;) {
            const uint32_t count = std::min(size - done, kPage);
            const std::span<uint8_t> bytes(page.data(), count);
            if (!mMemory.ReadBytes(source + done, bytes) ||
                !mMemory.WriteHostBytes(target + done, bytes)) {
                throw Failure{kInvalidMemoryState};
            }
            done += count;
        }
    }
    // Backs the pages of [address, address + size) that have none yet.
    void Back(uint32_t address, uint32_t size, bool executable) {
        const uint32_t end = address + size;
        for (uint32_t at = address; at < end;) {
            if (mMemory.IsMapped(at, kPage)) {
                at += kPage;
                continue;
            }
            uint32_t stop = at + kPage;
            while (stop < end && !mMemory.IsMapped(stop, kPage)) stop += kPage;
            char name[32];
            std::snprintf(name, sizeof(name), "ctr_cro_%s_%08x", executable ? "code" : "image", at);
            std::string error;
            if (!mMemory.MapRegion({name, at, stop - at, false, executable, {}}, &error)) {
                std::fprintf(stderr, "[ctr-host] ldr:ro cannot map %s: %s\n", name, error.c_str());
                throw Failure{kInvalidMemoryState};
            }
            at = stop;
        }
    }
    std::string String(uint32_t address, uint32_t limit) const {
        std::string text;
        for (uint32_t i = 0; i < limit; ++i) {
            const char c = static_cast<char>(Read8(address + i));
            if (c == 0) break;
            text.push_back(c);
        }
        return text;
    }
    bool WritableBuffer(uint32_t address, uint32_t size) const {
        if (static_cast<uint64_t>(address) + size > 0x40000000ULL) return false;
        for (uint32_t at = 0; at < size; at += kPage) {
            if (!mMemory.IsWritable(address + at, kPage)) return false;
        }
        return true;
    }

  private:
    NativeA32Memory& mMemory;
};

// A module whose header is mapped at Base; its code runs at Fixed (= Base for
// the CRS, whose segments are those of the main executable).
class Module {
  public:
    Module(Guest& guest, uint32_t base, uint32_t fixed) : G(guest), Base(base), Fixed(fixed) {}

    Guest& G;
    uint32_t Base;
    uint32_t Fixed;

    uint32_t Get(uint32_t field) const { return G.Read32(Base + field); }
    void Set(uint32_t field, uint32_t value) { G.Write32(Base + field, value); }
    uint32_t Entry(uint32_t field, uint32_t index, uint32_t size) const {
        return Get(field) + index * size;
    }

    Segment GetSegment(uint32_t index) const {
        const uint32_t at = Entry(kSegments, index, 12U);
        return {G.Read32(at), G.Read32(at + 4U), G.Read32(at + 8U)};
    }
    // The address a segment tag names; 0 when it names none.
    uint32_t Resolve(uint32_t tag) const {
        const uint32_t index = tag & 0xFU;
        if (index >= Get(kSegments + 4U)) return 0U;
        const Segment segment = GetSegment(index);
        const uint32_t offset = tag >> 4U;
        return offset < segment.Size ? segment.Offset + offset : 0U;
    }
    uint32_t OnUnresolved() const { return Resolve(Get(kOnUnresolved)); }

    std::string Name() const { return G.String(Get(kModuleName), Get(kModuleName + 4U)); }

    Relocation ReadRelocation(uint32_t at) const {
        const uint32_t word = G.Read32(at + 4U);
        return {G.Read32(at), static_cast<uint8_t>(word), static_cast<uint8_t>(word >> 8U),
                static_cast<uint8_t>(word >> 16U), G.Read32(at + 8U)};
    }

    void Relocate(uint32_t target, uint8_t type, uint32_t addend, uint32_t symbol, uint32_t future) {
        switch (type) {
        case 0: return;
        case 2:
        case 38: G.Write32(target, symbol + addend); return;
        case 3: G.Write32(target, symbol + addend - future); return;
        default:
            std::fprintf(stderr, "[ctr-host] ldr:ro relocation type %u is not supported\n", type);
            throw Failure{FormatError(0x22U)};
        }
    }

    // Points every relocation of a batch at `symbol`.
    void RelocateBatch(uint32_t batch, uint32_t symbol, bool reset = false) {
        if (symbol == 0U && !reset) throw Failure{FormatError(0x10U)};
        for (uint32_t at = batch;; at += 12U) {
            const Relocation relocation = ReadRelocation(at);
            const uint32_t target = Resolve(relocation.Target);
            if (target == 0U) throw Failure{FormatError(0x12U)};
            Relocate(target, relocation.Type, relocation.Addend, symbol, target);
            if (relocation.BatchEndOrSymbolSegment != 0U) break;
        }
        G.Write8(batch + 6U, reset ? 0U : 1U);
    }

    // Binary radix tree over the export names.
    uint32_t FindExport(const std::string& name) const {
        const uint32_t nodes = Get(kExportTree + 4U);
        if (nodes == 0U) return 0U;
        const auto node = [&](uint32_t index) {
            if (index >= nodes) throw Failure{FormatError(0x11U)};
            return Entry(kExportTree, index, 8U);
        };
        // {test bit u16, left u16, right u16, export index u16}; a child is
        // {index:15, is_end:1}.
        uint32_t next = G.Read32(node(0U)) >> 16U;
        uint32_t found = 0U;
        for (uint32_t steps = 0;; ++steps) {
            if (steps > nodes) throw Failure{FormatError(0x11U)};
            const uint32_t at = node(next & 0x7FFFU);
            const uint32_t low = G.Read32(at);
            const uint32_t high = G.Read32(at + 4U);
            if ((next & 0x8000U) != 0U) {
                found = high >> 16U;
                break;
            }
            const uint32_t byte = (low & 0xFFFFU) >> 3U;
            const uint32_t bit = low & 7U;
            const bool right =
                byte < name.size() && ((static_cast<uint8_t>(name[byte]) >> bit) & 1U) != 0U;
            next = right ? (high & 0xFFFFU) : (low >> 16U);
        }
        if (found >= Get(kNamedExports + 4U)) return 0U;
        const uint32_t entry = Entry(kNamedExports, found, 8U);
        if (G.String(G.Read32(entry), Get(kExportStrings + 4U)) != name) return 0U;
        return Resolve(G.Read32(entry + 4U));
    }

    // Offsets in the file -> addresses. Table order and bounds are checked first.
    void RebaseHeader(uint32_t size) {
        const uint32_t error = FormatError(0x11U);
        if (Get(kMagic) != kMagicCro || Get(kNext) != 0U || Get(kPrevious) != 0U ||
            Get(kFixedSize) != 0U || Get(kFileSize) > size || Get(kCode) < kHeaderSize) {
            throw Failure{error};
        }
        constexpr std::array<uint32_t, 17> kOrder{
            kCode, kModuleName, kSegments, kNamedExports, kExportTree, kIndexedExports,
            kExportStrings, kImportModules, kExternalRelocations, kNamedImports, kIndexedImports,
            kAnonymousImports, kImportStrings, kStaticAnonymous, kInternalRelocations,
            kStaticRelocations, kData};
        for (size_t i = 1; i < kOrder.size(); ++i) {
            if (Get(kOrder[i]) < Get(kOrder[i - 1U])) throw Failure{error};
        }
        for (uint32_t i = 0; i < kEntrySizes.size(); ++i) {
            const uint32_t field = kCode + i * 8U;
            const uint64_t end = Get(field) + static_cast<uint64_t>(Get(field + 4U)) * kEntrySizes[i];
            if (end > size) throw Failure{error};
        }
        ShiftHeader(false);
        const auto terminated = [&](uint32_t field) {
            const uint32_t length = Get(field + 4U);
            return length == 0U || G.Read8(Get(field) + length - 1U) == 0U;
        };
        if (!terminated(kModuleName) || !terminated(kExportStrings) || !terminated(kImportStrings)) {
            throw Failure{FormatError(0x0BU)};
        }
    }

    void ShiftHeader(bool back) {
        const auto shift = [&](uint32_t field, uint32_t base) {
            const uint32_t value = Get(field);
            if (value != 0U) Set(field, back ? value - base : value + base);
        };
        shift(kNameOffset, Base);
        for (uint32_t i = 0; i < kEntrySizes.size(); ++i) {
            const uint32_t field = kCode + i * 8U;
            // The code range is what the title registers for unwinding: PCs.
            shift(field, field == kCode ? Fixed : Base);
        }
    }

    // Moves the pointer at `offset` of each entry of a table.
    void ShiftTable(uint32_t field, uint32_t size, uint32_t offset, bool back) {
        const uint32_t count = Get(field + 4U);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = Entry(field, i, size) + offset;
            const uint32_t value = G.Read32(at);
            if (value != 0U) G.Write32(at, back ? value - Base : value + Base);
        }
    }

    void ShiftTables(bool back) {
        ShiftTable(kNamedExports, 8U, 0U, back);
        ShiftTable(kImportModules, 20U, 0U, back);
        ShiftTable(kImportModules, 20U, 4U, back);
        ShiftTable(kImportModules, 20U, 12U, back);
        ShiftTable(kNamedImports, 8U, 0U, back);
        ShiftTable(kNamedImports, 8U, 4U, back);
        ShiftTable(kIndexedImports, 8U, 4U, back);
        ShiftTable(kAnonymousImports, 8U, 4U, back);
    }

    // Returns the address of the file's copy of .data.
    uint32_t RebaseSegments(const CtrCroLoadRequest& request) {
        uint32_t fileData = Base;
        const uint32_t count = Get(kSegments + 4U);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = Entry(kSegments, i, 12U);
            const Segment segment = GetSegment(i);
            if (segment.Type == kSegmentData) {
                if (segment.Size == 0U) continue;
                if (segment.Size > request.DataSize) throw Failure{kBufferTooSmall};
                fileData = Base + segment.Offset;
                G.Write32(at, request.DataAddress);
            } else if (segment.Type == kSegmentBss) {
                if (segment.Size == 0U) continue;
                if (segment.Size > request.BssSize) throw Failure{kBufferTooSmall};
                G.Write32(at, request.BssAddress);
            } else if (segment.Offset != 0U) {
                if (static_cast<uint64_t>(segment.Offset) + segment.Size > request.Size) {
                    throw Failure{FormatError(0x19U)};
                }
                G.Write32(at, segment.Offset + Fixed);
            }
        }
        return fileData;
    }

    void UnrebaseSegments() {
        const uint32_t count = Get(kSegments + 4U);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = Entry(kSegments, i, 12U);
            const Segment segment = GetSegment(i);
            uint32_t offset = 0U;
            if (segment.Type == kSegmentData) {
                offset = segment.Size == 0U ? segment.Offset : Get(kData) - Base;
            } else if (segment.Type != kSegmentBss && segment.Offset != 0U) {
                offset = segment.Offset - Fixed;
            }
            G.Write32(at, offset);
        }
    }

    void ResetExternalRelocations() {
        const uint32_t count = Get(kExternalRelocations + 4U);
        const uint32_t unresolved = OnUnresolved();
        bool first = true;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t at = Entry(kExternalRelocations, i, 12U);
            const Relocation relocation = ReadRelocation(at);
            const uint32_t target = Resolve(relocation.Target);
            if (target == 0U) throw Failure{FormatError(0x12U)};
            Relocate(target, relocation.Type, relocation.Addend, unresolved, target);
            if (first) G.Write8(at + 6U, 0U);
            first = relocation.BatchEndOrSymbolSegment != 0U;
        }
        if (!first) throw Failure{FormatError(0x12U)};
    }

    void ApplyInternalRelocations(uint32_t fileData) {
        const uint32_t count = Get(kInternalRelocations + 4U);
        const uint32_t segments = Get(kSegments + 4U);
        for (uint32_t i = 0; i < count; ++i) {
            const Relocation relocation = ReadRelocation(Entry(kInternalRelocations, i, 12U));
            const uint32_t future = Resolve(relocation.Target);
            if (future == 0U || relocation.BatchEndOrSymbolSegment >= segments) {
                throw Failure{FormatError(0x15U)};
            }
            const bool data = GetSegment(relocation.Target & 0xFU).Type == kSegmentData;
            Relocate(data ? fileData + (relocation.Target >> 4U) : future, relocation.Type,
                     relocation.Addend, GetSegment(relocation.BatchEndOrSymbolSegment).Offset, future);
        }
    }

    std::string ImportName(uint32_t entry) const {
        return G.String(G.Read32(entry), Get(kImportStrings + 4U));
    }
    bool Resolved(uint32_t batch) const { return ReadRelocation(batch).Resolved != 0U; }

    // Imports of this module that `source` exports by name.
    void BindNames(const Module& source, bool reset) {
        const uint32_t count = Get(kNamedImports + 4U);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t entry = Entry(kNamedImports, i, 8U);
            const uint32_t batch = G.Read32(entry + 4U);
            if (Resolved(batch) != reset) continue;
            const uint32_t symbol = source.FindExport(ImportName(entry));
            if (symbol == 0U) continue;
            RelocateBatch(batch, reset ? OnUnresolved() : symbol, reset);
        }
    }

    // Imports of this module by index or position in `source`.
    void BindModule(const Module& source, const std::string& sourceName, bool reset) {
        const uint32_t modules = Get(kImportModules + 4U);
        for (uint32_t i = 0; i < modules; ++i) {
            const uint32_t entry = Entry(kImportModules, i, 20U);
            if (ImportName(entry) != sourceName) continue;
            const uint32_t indexed = G.Read32(entry + 4U);
            const uint32_t indexedCount = G.Read32(entry + 8U);
            for (uint32_t j = 0; j < indexedCount; ++j) {
                const uint32_t at = indexed + j * 8U;
                if (reset) {
                    RelocateBatch(G.Read32(at + 4U), OnUnresolved(), true);
                    continue;
                }
                const uint32_t index = G.Read32(at);
                if (index >= source.Get(kIndexedExports + 4U)) throw Failure{FormatError(0x14U)};
                const uint32_t symbol =
                    source.Resolve(G.Read32(source.Entry(kIndexedExports, index, 4U)));
                RelocateBatch(G.Read32(at + 4U), symbol);
            }
            const uint32_t anonymous = G.Read32(entry + 12U);
            const uint32_t anonymousCount = G.Read32(entry + 16U);
            for (uint32_t j = 0; j < anonymousCount; ++j) {
                const uint32_t at = anonymous + j * 8U;
                RelocateBatch(G.Read32(at + 4U),
                              reset ? OnUnresolved() : source.Resolve(G.Read32(at)), reset);
            }
        }
    }

    void ResetImports() {
        const uint32_t unresolved = OnUnresolved();
        for (const uint32_t field : {kNamedImports, kIndexedImports, kAnonymousImports}) {
            const uint32_t count = Get(field + 4U);
            for (uint32_t i = 0; i < count; ++i) {
                RelocateBatch(G.Read32(Entry(field, i, 8U) + 4U), unresolved, true);
            }
        }
    }

    // Drops the tables a fix level no longer needs; returns the bytes kept.
    uint32_t Fix(uint32_t level) {
        const uint32_t barrier = kFixBarriers[level];
        uint32_t end = std::max(kHeaderSize, Get(kCode) - Fixed + Get(kCode + 4U));
        for (uint32_t i = 2; i < kEntrySizes.size() && kCode + i * 8U < barrier; ++i) {
            const uint32_t field = kCode + i * 8U;
            end = std::max(end, Get(field) - Base + Get(field + 4U) * kEntrySizes[i]);
        }
        if (level != 0U) {
            Set(kMagic, kMagicFixed);
            for (uint32_t field = barrier; field < kHeaderSize; field += 8U) {
                Set(field, Base + end);
                Set(field + 4U, 0U);
            }
        }
        end = (end + kPage - 1U) & ~(kPage - 1U);
        Set(kFixedSize, end);
        return end;
    }
};

class Linker {
  public:
    Linker(NativeA32Memory& memory, std::span<const CtrCroModule> modules, uint32_t crs)
        : G(memory), Modules(modules), Crs(crs) {}

    Guest G;
    std::span<const CtrCroModule> Modules;
    uint32_t Crs;

    const CtrCroModule* Find(uint32_t address) const {
        std::array<uint8_t, 32> id{};
        for (uint32_t i = 0; i < id.size(); ++i) id[i] = G.Read8(address + i);
        const auto found = std::find_if(Modules.begin(), Modules.end(),
                                        [&](const CtrCroModule& module) { return module.Id == id; });
        return found == Modules.end() ? nullptr : &*found;
    }
    Module At(uint32_t address) {
        if (address == Crs) return Module(G, address, address);
        const auto* known = Find(address);
        if (known == nullptr) throw Failure{kNotLoaded};
        return Module(G, address, known->Address);
    }
    // A module the title names in a request.
    Module Loaded(uint32_t address) {
        if (address % kPage != 0U) throw Failure{kMisalignedAddress};
        const uint32_t magic = G.Read32(address + kMagic);
        if (magic != kMagicCro && magic != kMagicFixed) throw Failure{kNotLoaded};
        return At(address);
    }

    // The CRS, then the automatically linked modules; stops when `visit` returns false.
    void ForEachAutoLinked(const std::function<bool(Module&)>& visit) {
        for (uint32_t at = Crs, steps = 0; at != 0U; ++steps) {
            if (steps > Modules.size() + 1U) throw Failure{FormatError(0x11U)};
            Module module = At(at);
            const uint32_t next = module.Get(kNext);
            if (!visit(module)) return;
            at = next;
        }
    }

    bool Listed(uint32_t head, uint32_t fixed) {
        for (uint32_t steps = 0; head != 0U && steps <= Modules.size(); ++steps) {
            Module module = At(head);
            if (module.Fixed == fixed) return true;
            head = module.Get(kNext);
        }
        return false;
    }

    void Link(Module& module, bool linkFileData) {
        uint32_t dataEntry = 0U;
        uint32_t dataAddress = 0U;
        if (linkFileData) {
            const uint32_t count = module.Get(kSegments + 4U);
            for (uint32_t i = 0; i < count; ++i) {
                if (module.GetSegment(i).Type != kSegmentData) continue;
                dataEntry = module.Entry(kSegments, i, 12U);
                dataAddress = G.Read32(dataEntry);
                G.Write32(dataEntry, module.Get(kData));
                break;
            }
        }
        const auto restore = [&] {
            if (dataEntry != 0U) G.Write32(dataEntry, dataAddress);
        };
        try {
            ForEachAutoLinked([&](Module& source) {
                module.BindNames(source, false);
                return true;
            });
            // One source per imported module: the first of that name.
            std::vector<std::string> bound;
            ForEachAutoLinked([&](Module& source) {
                const std::string name = source.Name();
                if (std::find(bound.begin(), bound.end(), name) == bound.end()) {
                    module.BindModule(source, name, false);
                    bound.push_back(name);
                }
                return true;
            });
        } catch (...) {
            restore();
            throw;
        }
        restore();
        const std::string name = module.Name();
        ForEachAutoLinked([&](Module& target) {
            target.BindNames(module, false);
            target.BindModule(module, name, false);
            return true;
        });
    }

    void Unlink(Module& module) {
        module.ResetImports();
        const std::string name = module.Name();
        ForEachAutoLinked([&](Module& target) {
            target.BindNames(module, true);
            target.BindModule(module, name, true);
            return true;
        });
    }

    // Circular on Previous only: the head's Previous is the tail.
    void Register(Module& module, bool autoLink) {
        Module crs = At(Crs);
        const uint32_t list = autoLink ? kNext : kPrevious;
        const uint32_t headAddress = crs.Get(list);
        if (headAddress != 0U) {
            Module head = At(headAddress);
            Module tail = At(head.Get(kPrevious));
            module.Set(kPrevious, tail.Base);
            tail.Set(kNext, module.Base);
            head.Set(kPrevious, module.Base);
        } else {
            module.Set(kPrevious, module.Base);
            crs.Set(list, module.Base);
        }
        module.Set(kNext, 0U);
    }

    void Unregister(Module& module) {
        Module crs = At(Crs);
        const uint32_t next = module.Get(kNext);
        const uint32_t previous = module.Get(kPrevious);
        bool found = false;
        for (const uint32_t list : {kNext, kPrevious}) {
            const uint32_t head = crs.Get(list);
            if (head == 0U) continue;
            if (head == module.Base) {
                crs.Set(list, next);
                if (next != 0U) At(next).Set(kPrevious, previous);
                found = true;
                break;
            }
            for (uint32_t at = head, steps = 0; at != 0U && steps <= Modules.size(); ++steps) {
                Module item = At(at);
                at = item.Get(kNext);
                if (at != module.Base) continue;
                item.Set(kNext, next);
                At(next != 0U ? next : head).Set(kPrevious, item.Base);
                found = true;
                break;
            }
            if (found) break;
        }
        if (!found) throw Failure{kNotLoaded};
        module.Set(kNext, 0U);
        module.Set(kPrevious, 0U);
    }
};

template <typename Body>
uint32_t Guarded(Body body) {
    try {
        return body();
    } catch (const Failure& failure) {
        return failure.Result;
    }
}

uint32_t CheckPlacement(const Guest& guest, uint32_t buffer, uint32_t address, uint32_t size) {
    if (size < kHeaderSize) return kBufferTooSmall;
    if (buffer % kPage != 0U || address % kPage != 0U) return kMisalignedAddress;
    if (size % kPage != 0U) return kMisalignedSize;
    if (!guest.WritableBuffer(buffer, size)) return kInvalidMemoryState;
    if (address < kProcessImageBegin || static_cast<uint64_t>(address) + size > kProcessImageEnd) {
        return kIllegalAddress;
    }
    return kSuccess;
}

} // namespace

std::string CtrCroLoader::ModuleName(uint32_t address) const {
    try {
        Guest guest(mMemory);
        const std::string name = Module(guest, address, address).Name();
        return name.empty() ? "?" : name;
    } catch (const Failure&) {
        return "?";
    }
}

uint32_t CtrCroLoader::Initialize(uint32_t* loadedCrs, uint32_t buffer, uint32_t size,
                                  uint32_t address) {
    if (*loadedCrs != 0U) return kAlreadyInitialized;
    return Guarded([&] {
        Linker linker(mMemory, mModules, address);
        if (const uint32_t error = CheckPlacement(linker.G, buffer, address, size)) return error;
        linker.G.Back(address, size, false);
        linker.G.Copy(address, buffer, size);
        Module crs = linker.At(address);
        crs.Set(kNext, 0U);
        crs.Set(kPrevious, 0U);
        crs.RebaseHeader(size);
        crs.ShiftTables(false);
        crs.ResetExternalRelocations();
        // The main executable is already linked: nothing of its own to relocate.
        if (crs.Get(kInternalRelocations + 4U) != 0U) return FormatError(0x15U);
        *loadedCrs = address;
        return kSuccess;
    });
}

uint32_t CtrCroLoader::Load(uint32_t crs, const CtrCroLoadRequest& request, uint32_t* fixedSize) {
    *fixedSize = 0U;
    if (crs == 0U) return kNotInitialized;
    return Guarded([&] {
        Linker linker(mMemory, mModules, crs);
        Guest& guest = linker.G;
        if (const uint32_t error =
                CheckPlacement(guest, request.Buffer, request.Address, request.Size)) {
            return error;
        }
        if (request.Zero != 0U) return kZeroNotZero;
        if (request.FixLevel >= kFixBarriers.size()) return FormatError(0x11U);
        const CtrCroModule* known = linker.Find(request.Buffer);
        if (known == nullptr || known->MappedSize < request.Size) {
            std::fprintf(stderr,
                         "[ctr-host] ldr:ro module at 0x%08x (0x%x bytes) was not translated\n",
                         request.Buffer, request.Size);
            return kNotLoaded;
        }
        Module root = linker.At(crs);
        if (linker.Listed(root.Get(kNext), known->Address) ||
            linker.Listed(root.Get(kPrevious), known->Address)) {
            std::fprintf(stderr, "[ctr-host] ldr:ro module %s is already loaded\n",
                         known->Name.c_str());
            return kNotLoaded;
        }
        guest.Back(request.Address, request.Size, false);
        guest.Back(known->Address, known->MappedSize, true);
        guest.Copy(request.Address, request.Buffer, request.Size);
        guest.Copy(known->Address, request.Buffer, request.Size);

        static const bool trace = std::getenv("SM3DL_CRO_TRACE") != nullptr;
        if (trace) std::fprintf(stderr, "[ctr-host] ldr:ro loads %s\n", known->Name.c_str());

        Module module = linker.At(request.Address);
        module.RebaseHeader(request.Size);
        if (module.Get(kStaticAnonymous + 4U) != 0U) {
            std::fprintf(stderr, "[ctr-host] ldr:ro module %s has static relocations\n",
                         known->Name.c_str());
            return FormatError(0x16U);
        }
        const uint32_t fileData = module.RebaseSegments(request);
        module.ShiftTables(false);
        module.ResetExternalRelocations();
        module.ApplyInternalRelocations(fileData);
        // Destructors registered by the module go through the main
        // executable's replacement of __aeabi_atexit.
        const uint32_t names = module.Get(kNamedImports + 4U);
        for (uint32_t i = 0; i < names; ++i) {
            const uint32_t entry = module.Entry(kNamedImports, i, 8U);
            if (module.ImportName(entry) != "__aeabi_atexit") continue;
            linker.ForEachAutoLinked([&](Module& source) {
                const uint32_t symbol = source.FindExport("nnroAeabiAtexit_");
                if (symbol == 0U) return true;
                module.RelocateBatch(guest.Read32(entry + 4U), symbol);
                return false;
            });
        }
        linker.Link(module, request.LinkFileData);
        linker.Register(module, request.AutoLink);
        *fixedSize = module.Fix(request.FixLevel);
        // On the console both addresses are the same pages; the title takes
        // the initial .data from either.
        guest.Copy(request.Buffer, request.Address, request.Size);
        // nnroAeabiAtexit_ finds the header of the calling module by rounding
        // an address in its code (__dso_handle) down to the page, which here is
        // the fixed address: the linked header goes there too.
        guest.Copy(known->Address, request.Address, kHeaderSize);
        return kSuccess;
    });
}

uint32_t CtrCroLoader::Unload(uint32_t crs, uint32_t address, uint32_t buffer) {
    if (crs == 0U) return kNotInitialized;
    return Guarded([&] {
        Linker linker(mMemory, mModules, crs);
        Module module = linker.Loaded(address);
        const uint32_t size = module.Get(kFixedSize);
        linker.Unregister(module);
        linker.Unlink(module);
        module.ShiftTables(true);
        module.UnrebaseSegments();
        module.Set(kFixedSize, 0U);
        module.ShiftHeader(true);
        if (!linker.G.WritableBuffer(buffer, size)) return kInvalidMemoryState;
        linker.G.Copy(buffer, address, size);
        return kSuccess;
    });
}

uint32_t CtrCroLoader::Link(uint32_t crs, uint32_t address) {
    if (crs == 0U) return kNotInitialized;
    return Guarded([&] {
        Linker linker(mMemory, mModules, crs);
        Module module = linker.Loaded(address);
        linker.Link(module, false);
        return kSuccess;
    });
}

uint32_t CtrCroLoader::Unlink(uint32_t crs, uint32_t address) {
    if (crs == 0U) return kNotInitialized;
    return Guarded([&] {
        Linker linker(mMemory, mModules, crs);
        Module module = linker.Loaded(address);
        linker.Unlink(module);
        return kSuccess;
    });
}

uint32_t CtrCroLoader::Shutdown(uint32_t* loadedCrs, uint32_t buffer) {
    if (*loadedCrs == 0U) return kNotInitialized;
    return Guarded([&] {
        Linker linker(mMemory, mModules, *loadedCrs);
        Module crs = linker.At(*loadedCrs);
        const uint32_t size = (crs.Get(kFileSize) + kPage - 1U) & ~(kPage - 1U);
        crs.ShiftTables(true);
        crs.Set(kNext, 0U);
        crs.Set(kPrevious, 0U);
        crs.Set(kFixedSize, 0U);
        crs.ShiftHeader(true);
        if (!linker.G.WritableBuffer(buffer, size)) return kInvalidMemoryState;
        linker.G.Copy(buffer, *loadedCrs, size);
        *loadedCrs = 0U;
        return kSuccess;
    });
}

} // namespace Sm3dlNativeGame
