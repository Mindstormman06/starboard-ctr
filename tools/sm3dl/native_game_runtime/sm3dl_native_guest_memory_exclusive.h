#pragma once

// Guest memory and a second reading thread (the GX worker,
// oot3d_native_pica_gx_worker.h).
//
// The worker reads guest memory through NativeA32Memory::SynchronousReadView,
// RangeWriteGeneration and IsMapped while the game thread runs the guest.
// Guest writes beside those reads are part of the arrangement (the game does
// not touch what it gave the GPU until the completion interrupt). What must
// not happen under a reader is a change of the memory object's own tables:
// the region list, the page table, the deferred writes, the lists of escaped
// pointers. NativeA32Memory calls GuestMemoryBeforeTableChange() before each
// such change; with a worker installed that waits until the worker has
// nothing left (from the worker's own thread it returns at once). Without a
// hook it is one load of a null pointer.

namespace Oot3dNativeGame {

using GuestMemoryTableChangeHook = void (*)(void* user);

void SetGuestMemoryTableChangeHook(GuestMemoryTableChangeHook hook,
                                   void* user) noexcept;
void GuestMemoryBeforeTableChange() noexcept;

} // namespace Oot3dNativeGame
