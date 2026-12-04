#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Sm3dl::Renderer {

bool DecodePicaTextureRgba8(
    uint8_t nativeFormat, uint16_t width, uint16_t height,
    std::span<const uint8_t> nativeBytes, std::vector<uint8_t>& rgba8,
    std::string* error = nullptr);

// The same decode by the per-pixel reference path only (no single-pass fast
// path): the host tests compare the two byte for byte.
bool DecodePicaTextureRgba8Reference(
    uint8_t nativeFormat, uint16_t width, uint16_t height,
    std::span<const uint8_t> nativeBytes, std::vector<uint8_t>& rgba8,
    std::string* error = nullptr);

} // namespace Sm3dl::Renderer
