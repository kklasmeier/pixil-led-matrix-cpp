// Shared consumer types (Phase 2 C1).
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <variant>

namespace pixil::consumer {

inline constexpr int kWidth = 64;
inline constexpr int kHeight = 64;
// Default inbox limits (overridable via --inbox-capacity / --inbox-bytes).
// Count bound is ~40s of 4-cmd frames at 30 fps; byte bound protects the Pi
// when scripts send large draw_batch entries.
inline constexpr size_t kInboxCapacity = 20000;
inline constexpr size_t kInboxByteCapacity = 64ull * 1024ull * 1024ull;

// Drawing-buffer transparent sentinel (legacy TRANSPARENT_COLOR).
inline constexpr uint8_t kTransparentR = 0;
inline constexpr uint8_t kTransparentG = 0;
inline constexpr uint8_t kTransparentB = 1;

struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

inline bool is_transparent(Rgb c) {
    return c.r == kTransparentR && c.g == kTransparentG && c.b == kTransparentB;
}

// Resolved wire color: base RGB plus transparent flag (producer already looked up names).
struct ColorArg {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    bool transparent = false;

    static ColorArg rgb(uint8_t r, uint8_t g, uint8_t b) { return ColorArg{r, g, b, false}; }
    static ColorArg make_transparent() { return ColorArg{0, 0, 0, true}; }
};

using Pixel = Rgb;
using Buffer = std::array<Pixel, kWidth * kHeight>;

inline Pixel& at(Buffer& buf, int x, int y) { return buf[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)]; }
inline const Pixel& at(const Buffer& buf, int x, int y) {
    return buf[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)];
}

}  // namespace pixil::consumer
