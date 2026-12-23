// ldr:ro loader on two synthetic modules and a static module.
#include "ctr_cro_loader.h"
#include "sm3dl_native_a32_memory.h"

#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace Sm3dlNativeGame;

namespace {

constexpr uint32_t kHeap = 0x08000000U;
constexpr uint32_t kImage = 0x00700000U;
constexpr uint32_t kFixedA = 0x05000000U, kFixedB = 0x05001000U;
constexpr uint32_t kUnresolvedTag = 0x000U; // .text + 0

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Builder {
    std::vector<uint8_t> Bytes = std::vector<uint8_t>(0x1000U, 0U);
    uint32_t Cursor = 0x138U;

    explicit Builder(uint8_t id) {
        Bytes[0] = id;
        std::memcpy(Bytes.data() + 0x80U, "CRO0", 4U);
        for (uint32_t field = 0xA0U; field < 0xB0U; field += 4U) Put(field, 0xFFFFFFFFU);
    }
    void Put(uint32_t at, uint32_t value) {
        for (uint32_t i = 0; i < 4U; ++i) Bytes[at + i] = static_cast<uint8_t>(value >> (i * 8U));
    }
    // Appends `words` as the table of header field `field`.
    uint32_t Table(uint32_t field, uint32_t count, const std::vector<uint32_t>& words) {
        const uint32_t at = Cursor;
        for (const uint32_t word : words) {
            Put(Cursor, word);
            Cursor += 4U;
        }
        Put(field, at);
        Put(field + 4U, count);
        return at;
    }
    void Text(uint32_t field, const std::string& text) {
        std::memcpy(Bytes.data() + Cursor, text.data(), text.size());
        Put(field, Cursor);
        Put(field + 4U, static_cast<uint32_t>(text.size()));
        Cursor = (Cursor + static_cast<uint32_t>(text.size()) + 3U) & ~3U;
    }
};

constexpr uint32_t Tag(uint32_t segment, uint32_t offset) { return (offset << 4U) | segment; }

// {target, type 2 | last | resolved, addend}
std::vector<uint32_t> Reloc(uint32_t target, uint32_t lastOrSegment, uint32_t addend) {
    return {target, 2U | (lastOrSegment << 8U), addend};
}

// Module `name`: .text (0x20 bytes), .rodata (8), .data (8), .bss (0x10).
// Exports `exported` = .text + 0x10; imports `imported` into .text + 0x1C and .data + 4;
// .rodata + 0 -> .text + 0x10, .data + 0 -> .bss + 4.
std::vector<uint8_t> MakeModule(uint8_t id, const std::string& name, const std::string& exported,
                                const std::string& imported) {
    Builder b(id);
    b.Put(0xACU, kUnresolvedTag);
    b.Put(0xB0U, b.Cursor);
    b.Put(0xB4U, 0x28U);
    const uint32_t code = b.Cursor;
    b.Cursor += 0x28U;
    b.Text(0xC0U, name + '\0');
    b.Put(0x84U, b.Cursor - 4U);
    const uint32_t segments = b.Table(0xC8U, 4U, {code, 0x20U, 0U, code + 0x20U, 8U, 1U, 0U, 8U, 2U, 0U, 0x10U, 3U});
    const uint32_t exports = b.Table(0xD0U, 1U, {0U, Tag(0U, 0x10U)});
    // Root (left -> leaf 0, itself the end) and the export it names.
    b.Table(0xE8U, 1U, {0x80000000U, 0x00008000U});
    b.Table(0xD8U, 1U, {Tag(0U, 0x10U)});
    b.Text(0xE0U, exported + '\0');
    b.Put(exports, b.Cursor - ((static_cast<uint32_t>(exported.size()) + 4U) & ~3U));
    b.Table(0xF0U, 0U, {});
    std::vector<uint32_t> external = Reloc(Tag(0U, 0x1CU), 0U, 0U);
    const auto second = Reloc(Tag(2U, 4U), 1U, 8U);
    external.insert(external.end(), second.begin(), second.end());
    const uint32_t batch = b.Table(0xF8U, 2U, external);
    const uint32_t imports = b.Table(0x100U, 1U, {0U, batch});
    b.Table(0x108U, 0U, {});
    b.Table(0x110U, 0U, {});
    const uint32_t strings = b.Cursor;
    b.Text(0x118U, imported + '\0');
    b.Put(imports, strings);
    b.Table(0x120U, 0U, {});
    std::vector<uint32_t> internal = Reloc(Tag(1U, 0U), 0U, 0x10U);
    const auto data = Reloc(Tag(2U, 0U), 3U, 4U);
    internal.insert(internal.end(), data.begin(), data.end());
    b.Table(0x128U, 2U, internal);
    b.Table(0x130U, 0U, {});
    b.Put(0xB8U, b.Cursor);
    b.Put(0xBCU, 8U);
    b.Put(segments + 24U, b.Cursor);
    b.Put(0x90U, 0x1000U);
    return b.Bytes;
}

// The static module: the main executable's .text at 0x00100000 (no imports).
std::vector<uint8_t> MakeStatic(const std::string& exported) {
    Builder b(0xC5U);
    b.Put(0xB0U, 0x138U);
    b.Text(0xC0U, std::string("static") + '\0');
    b.Table(0xC8U, 1U, {0x00100000U, 0x1000U, 0U});
    const uint32_t exports = b.Table(0xD0U, 1U, {0U, Tag(0U, 0x40U)});
    b.Table(0xE8U, 1U, {0x80000000U, 0x00008000U});
    b.Table(0xD8U, 0U, {});
    const uint32_t strings = b.Cursor;
    b.Text(0xE0U, exported + '\0');
    b.Put(exports, strings);
    for (uint32_t field = 0xF0U; field < 0x138U; field += 8U) b.Table(field, 0U, {});
    b.Put(0xB8U, b.Cursor);
    b.Put(0x90U, 0x1000U);
    return b.Bytes;
}

struct Fixture {
    NativeA32Memory Memory;
    std::vector<CtrCroModule> Modules;
    uint32_t Crs = 0;

    Fixture() {
        std::string error;
        Require(Memory.MapRegion({"text", 0x00100000U, 0x1000U, false, true, {}}, &error) &&
                    Memory.MapRegion({"ctr_heap_0", kHeap, 0x10000U, true, false, {}}, &error),
                error);
        CtrCroModule a{"A", {}, kFixedA, 0x1000U};
        a.Id[0] = 1U;
        CtrCroModule b{"B", {}, kFixedB, 0x1000U};
        b.Id[0] = 2U;
        Modules = {a, b};
        Require(Memory.WriteBytes(kHeap, MakeStatic("fromStatic")), "write static");
        Require(Memory.WriteBytes(kHeap + 0x1000U, MakeModule(1U, "A", "fromA", "fromB")), "write A");
        Require(Memory.WriteBytes(kHeap + 0x2000U, MakeModule(2U, "B", "fromB", "fromStatic")), "write B");
    }
    CtrCroLoader Loader() { return CtrCroLoader(Memory, Modules); }
    uint32_t Word(uint32_t address) {
        uint32_t value = 0;
        Require(Memory.Read32(address, &value), "unreadable word");
        return value;
    }
    CtrCroLoadRequest Request(uint32_t index) const {
        CtrCroLoadRequest r;
        r.Buffer = kHeap + 0x1000U * (index + 1U);
        r.Address = kImage + 0x1000U * (index + 1U);
        r.Size = 0x1000U;
        r.DataAddress = kHeap + 0x8000U + 0x100U * index;
        r.DataSize = 8U;
        r.BssAddress = r.DataAddress + 0x40U;
        r.BssSize = 0x10U;
        r.AutoLink = true;
        r.LinkFileData = true;
        return r;
    }
};

constexpr uint32_t kText = 0x138U, kRo = kText + 0x20U;

void TestLoadLinksAndUnloads() {
    Fixture f;
    auto loader = f.Loader();
    uint32_t fixedSize = 0;
    Require(loader.Load(f.Crs, f.Request(0), &fixedSize) == 0xD9612FF8U, "load before Initialize");
    Require(loader.Initialize(&f.Crs, kHeap, 0x1000U, kImage) == 0U && f.Crs == kImage, "Initialize");
    Require(loader.Initialize(&f.Crs, kHeap, 0x1000U, kImage) == 0xD9612FF9U, "second Initialize");

    const auto a = f.Request(0);
    Require(loader.Load(f.Crs, a, &fixedSize) == 0U && fixedSize == 0x1000U, "load A");
    Require(loader.ModuleName(a.Address) == "A", "module name");
    // Title-visible addresses: code at the fixed address, tables where asked.
    Require(f.Word(a.Address + 0xB0U) == kFixedA + kText, "code range is not the translated one");
    Require(f.Word(f.Word(a.Address + 0xC8U)) == kFixedA + kText, "code segment");
    Require(f.Word(kFixedA + kRo) == kFixedA + kText + 0x10U, "internal pointer to code");
    // The page of the module's code starts with the linked header (nnroAeabiAtexit_).
    Require(f.Word(kFixedA + 0xC8U) == f.Word(a.Address + 0xC8U) &&
                f.Word(f.Word(kFixedA + 0xC8U)) == kFixedA + kText &&
                f.Word(kFixedA + 0xA0U) == 0xFFFFFFFFU,
            "header at the fixed address");
    const uint32_t fileData = f.Word(a.Address + 0xB8U);
    Require(fileData > a.Address && fileData < a.Address + a.Size, "file .data address");
    Require(f.Word(fileData) == a.BssAddress + 4U, "internal pointer to .bss");
    Require(f.Word(a.Buffer + (fileData - a.Address)) == a.BssAddress + 4U,
            "the buffer does not mirror the initial .data");
    // Its import is in B, not loaded yet: the unresolved handler.
    Require(f.Word(kFixedA + kText + 0x1CU) == kFixedA + kText, "unresolved import");
    Require(loader.Load(f.Crs, a, &fixedSize) == 0xD8A12C0DU, "the same module twice");

    const auto b = f.Request(1);
    Require(loader.Load(f.Crs, b, &fixedSize) == 0U, "load B");
    Require(f.Word(kFixedB + kText + 0x1CU) == 0x00100040U, "import from the static module");
    Require(f.Word(kFixedA + kText + 0x1CU) == kFixedB + kText + 0x10U, "import from a later module");
    Require(f.Word(kImage + 0x88U) == a.Address && f.Word(a.Address + 0x88U) == b.Address &&
                f.Word(a.Address + 0x8CU) == b.Address,
            "module list");

    Require(loader.Unload(f.Crs, b.Address, b.Buffer) == 0U, "unload B");
    Require(f.Word(kFixedA + kText + 0x1CU) == kFixedA + kText, "import still bound after unload");
    Require(f.Word(a.Address + 0x88U) == 0U && f.Word(a.Address + 0x8CU) == a.Address, "list after unload");
    Require(f.Word(b.Buffer + 0xB0U) == kText, "header not restored");
    // From the same buffer, somewhere else.
    auto again = b;
    again.Address = kImage + 0x9000U;
    Require(loader.Load(f.Crs, again, &fixedSize) == 0U, "reload B");
    Require(f.Word(kFixedA + kText + 0x1CU) == kFixedB + kText + 0x10U, "import after reload");
    Require(loader.Unload(f.Crs, a.Address, a.Buffer) == 0U, "unload the list head");
    Require(f.Word(kImage + 0x88U) == again.Address && f.Word(again.Address + 0x8CU) == again.Address,
            "list head after unload");
    Require(loader.Shutdown(&f.Crs, kHeap) == 0U && f.Crs == 0U, "Shutdown");
}

void TestRejects() {
    Fixture f;
    auto loader = f.Loader();
    uint32_t fixedSize = 1;
    Require(loader.Initialize(&f.Crs, kHeap + 4U, 0x1000U, kImage) == 0xD9012FF1U, "misaligned buffer");
    Require(loader.Initialize(&f.Crs, kHeap, 0x1000U, 0x05000000U) == 0xE1612C0FU, "outside the image area");
    Require(loader.Initialize(&f.Crs, kHeap, 0x1000U, kImage) == 0U, "Initialize");
    auto request = f.Request(0);
    request.DataSize = 4U;
    Require(loader.Load(f.Crs, request, &fixedSize) == 0xE0E12C1FU && fixedSize == 0U, "small .data");
    request = f.Request(0);
    Require(f.Memory.Write8(request.Buffer, 0x77U), "write id");
    Require(loader.Load(f.Crs, request, &fixedSize) == 0xD8A12C0DU, "an untranslated module loaded");
    Require(f.Memory.Write8(request.Buffer, 1U), "write id");
    Require(f.Memory.Write32(request.Buffer + 0xF8U, 0x00FFFFF0U), "write table");
    Require(loader.Load(f.Crs, request, &fixedSize) != 0U, "a corrupt table loaded");
    Require(loader.Unload(f.Crs, 0x00A00000U, request.Buffer) != 0U, "unload of nothing");
}

void TestFixDropsTables() {
    Fixture f;
    auto loader = f.Loader();
    Require(loader.Initialize(&f.Crs, kHeap, 0x1000U, kImage) == 0U, "Initialize");
    auto request = f.Request(1);
    request.FixLevel = 3U;
    uint32_t fixedSize = 0;
    Require(loader.Load(f.Crs, request, &fixedSize) == 0U && fixedSize == 0x1000U, "fixed load");
    Require(f.Word(request.Address + 0x80U) == 0x44584946U && f.Word(request.Address + 0xFCU) == 0U,
            "fixed header");
    Require(f.Word(kFixedB + kText + 0x1CU) == 0x00100040U, "fixed module lost its import");
    Require(loader.Unload(f.Crs, request.Address, request.Buffer) == 0U, "unload fixed");
}

} // namespace

int main() {
    try {
        TestLoadLinksAndUnloads();
        TestRejects();
        TestFixDropsTables();
    } catch (const std::exception& exception) {
        std::cerr << "ctr_cro_loader_tests: " << exception.what() << '\n';
        return 1;
    }
    std::cout << "ctr_cro_loader_tests: ok\n";
    return 0;
}
