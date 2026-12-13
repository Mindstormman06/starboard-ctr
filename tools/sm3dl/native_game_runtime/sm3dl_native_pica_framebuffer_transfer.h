#pragma once

// The display transfer that fills a screen's framebuffer.
//
// The renderer keeps the latest display transfer of each output address and
// shows, for each screen, the one that wrote its framebuffer. Most titles
// transfer exactly into the framebuffer (SM3DL, Luigi's Mansion), but a
// framebuffer may also start inside a transfer's output: Mario Kart 7
// transfers 416 lines of 256 pixels to 0x1F000000 and its top framebuffer
// starts 16 lines (0x2000 bytes) later, at 0x1F002000.

#include "sm3dl_native_pica_submission.h"

#include <array>
#include <cstdint>

namespace Sm3dlNativeGame {

// Bytes a display transfer writes: the output extent (halved by the 2:1
// scaling modes, flags bits 24-25) times the output format's pixel size
// (flags bits 12-14). 0 for a TextureCopy, whose extent is not a picture.
[[nodiscard]] constexpr uint64_t Sm3dlPicaDisplayTransferOutputBytes(
    const Sm3dlPicaDisplayTransfer& transfer) noexcept {
    if (transfer.TextureCopyBytes != 0U) return 0U;
    uint64_t width = transfer.OutputSize & 0xFFFFU;
    uint64_t height = transfer.OutputSize >> 16U;
    const uint32_t scaling = (transfer.Flags >> 24U) & 3U;
    if (scaling != 0U) width /= 2U;
    if (scaling == 2U) height /= 2U;
    // RGBA8, RGB8, RGB565, RGB5A1, RGBA4; other values are not formats.
    constexpr std::array<uint64_t, 8> kPixelBytes{4U, 3U, 2U, 2U, 2U, 0U, 0U, 0U};
    return width * height * kPixelBytes[(transfer.Flags >> 12U) & 7U];
}

// Whether `address` lies in the output of `transfer`.
[[nodiscard]] constexpr bool Sm3dlPicaDisplayTransferCovers(const Sm3dlPicaDisplayTransfer& transfer,
                                                            uint32_t address) noexcept {
    return address >= transfer.OutputAddress &&
           address - transfer.OutputAddress < Sm3dlPicaDisplayTransferOutputBytes(transfer);
}

// The transfer a framebuffer address shows, in `transfers` keyed by output
// address (std::map of Sm3dlPicaDisplayTransferSubmission): the one whose
// output starts there, else the one with the highest output address below
// it if its output contains the address; end() when there is none.
template <typename Transfers>
[[nodiscard]] typename Transfers::const_iterator FindSm3dlFramebufferTransfer(const Transfers& transfers,
                                                                             uint32_t address) {
    auto found = transfers.find(address);
    if (found != transfers.end() || address == 0U) return found;
    found = transfers.upper_bound(address);
    if (found == transfers.begin()) return transfers.end();
    --found;
    return Sm3dlPicaDisplayTransferCovers(found->second.Transfer, address) ? found : transfers.end();
}

} // namespace Sm3dlNativeGame
