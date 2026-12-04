#pragma once

#include "sm3dl_native_pica_frontend.h"

#include <cstdint>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace Sm3dlNativeGame {

struct Sm3dlAzaharPicaDrawMetadata {
  uint64_t CaptureIndex = 0;
  uint64_t FrameIndex = 0;
  uint64_t DrawIndex = 0;
  std::string DrawMode;
  uint32_t TriangleTopology = 0;
  std::string VertexProgramHash;
  std::string VertexSwizzleHash;
  uint32_t VertexEntryPoint = 0;
  uint32_t VertexProgramWords = 0;
  uint32_t VertexSwizzleWords = 0;
  bool GeometryShaderEnabled = false;
  std::string GeometryProgramHash;
  std::string GeometrySwizzleHash;
  uint32_t GeometryEntryPoint = 0;
  uint32_t GeometryProgramWords = 0;
  uint32_t GeometrySwizzleWords = 0;
  std::string FragmentConfigHash;
};

// Offline validation and shader-preparation adapter for instrumented Azahar.
// Live draws remain game-owned; captures are not a gameplay replay source.
bool DecodeSm3dlAzaharPicaDraw(const nlohmann::json &event,
                               Sm3dlPicaDrawPacket &packet,
                               Sm3dlAzaharPicaDrawMetadata &metadata,
                               std::string *error = nullptr);

// Optional preparation resources emitted once per frame (or on LUT changes).
// Callers resolve these by captured identity, never by a title/scene heuristic.
bool DecodeSm3dlAzaharShaderSeedProgram(const nlohmann::json& event,
    Sm3dlPicaShaderState& shader, std::string* error = nullptr);
bool DecodeSm3dlAzaharShaderSeedLuts(const nlohmann::json& event,
    Sm3dlPicaDrawPacket& packet, std::string* error = nullptr);

// Matches the identity tuple stored in sm3dl_azahar_shader_coverage_v1.
std::string
BuildSm3dlAzaharPipelineKey(const Sm3dlAzaharPicaDrawMetadata &metadata);

} // namespace Sm3dlNativeGame
