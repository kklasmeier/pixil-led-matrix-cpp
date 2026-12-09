#include "consumer/color_rgb.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace pixil::consumer {
namespace {

bool is_hex_digit(unsigned char c) {
    return std::isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int hex_nibble(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

std::string_view strip_quotes(std::string_view tok) {
    if (tok.size() >= 2) {
        char a = tok.front(), b = tok.back();
        if ((a == '"' && b == '"') || (a == '\'' && b == '\'')) {
            return tok.substr(1, tok.size() - 2);
        }
    }
    return tok;
}

Rgb scale(Rgb base, int intensity) {
    intensity = std::clamp(intensity, 0, 100);
    double s = intensity / 100.0;
    Rgb out{static_cast<uint8_t>(base.r * s), static_cast<uint8_t>(base.g * s), static_cast<uint8_t>(base.b * s)};
    // Dimming must not create the transparent sentinel.
    if (is_transparent(out)) out = {0, 0, 0};
    return out;
}

}  // namespace

Rgb resolve_color(const ColorArg& color, int intensity) {
    if (color.transparent) return {kTransparentR, kTransparentG, kTransparentB};
    return scale({color.r, color.g, color.b}, intensity);
}

std::optional<ColorArg> parse_color_token(std::string_view tok) {
    tok = strip_quotes(tok);
    if (tok.empty()) return std::nullopt;
    std::string lower(tok);
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower == "transparent") return ColorArg::make_transparent();
    if (tok.size() != 7 || tok[0] != '#') return std::nullopt;
    for (size_t i = 1; i < 7; ++i) {
        if (!is_hex_digit(static_cast<unsigned char>(tok[i]))) return std::nullopt;
    }
    uint8_t r = static_cast<uint8_t>((hex_nibble(tok[1]) << 4) | hex_nibble(tok[2]));
    uint8_t g = static_cast<uint8_t>((hex_nibble(tok[3]) << 4) | hex_nibble(tok[4]));
    uint8_t b = static_cast<uint8_t>((hex_nibble(tok[5]) << 4) | hex_nibble(tok[6]));
    return ColorArg::rgb(r, g, b);
}

}  // namespace pixil::consumer
