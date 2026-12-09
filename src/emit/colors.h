// Producer color resolution: named / spectral / "#RRGGBB" → wire RGB + transparent flag.
// Layout constants live in protocol/draw_wire.h.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "runtime/value.h"

namespace pixil {

struct WireColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    bool transparent = false;
};

// Named color → base RGB (+ transparent). Case-insensitive. nullopt if unknown.
std::optional<WireColor> named_wire_color(std::string_view name);

// Resolve a script color value to base RGB + transparent flag.
// Accepts spectral 0..99, named colors, and (when enabled) "#RRGGBB".
// Floats are rounded half-to-even and clamped to 0..99. Throws PixilError(Value).
WireColor color_from_value(const Value& v);

// Format for text / sprite_draw commands: "transparent" or "#RRGGBB" (uppercase).
std::string format_color_token(WireColor c);

// Spectral HSV → RGB (same formula the consumer used historically).
WireColor spectral_rgb(int i);

}  // namespace pixil
