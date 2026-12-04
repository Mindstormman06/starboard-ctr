#pragma once

// The SM3DL grass source and mask rules the product ships (the maintainer's
// profile in sm3dl_product_graphics.inc), as the persistence layer's
// {"Sources", "Masks"} title defaults.

#include <nlohmann/json.hpp>

namespace Sm3dlNativeGame {

inline nlohmann::json Sm3dlTitleGrassRuleDefaults() {
    const auto defaults = nlohmann::json::parse(
#include "sm3dl_product_graphics.inc"
    );
    const auto& grass = defaults.at("Grass");
    return {{"Sources", grass.at("Sources")},
            {"Masks", grass.value("Masks", nlohmann::json::array())}};
}

} // namespace Sm3dlNativeGame
