#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "consumer/types.h"

namespace pixil::consumer {

// Apply intensity to a resolved ColorArg. Transparent stays the sentinel.
Rgb resolve_color(const ColorArg& color, int intensity);

// Text / sprite_draw color token: "#RRGGBB" or "transparent" (quoted or bare, either case).
std::optional<ColorArg> parse_color_token(std::string_view tok);

}  // namespace pixil::consumer
