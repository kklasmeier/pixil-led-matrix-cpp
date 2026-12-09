#include "emit/colors.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>

namespace pixil {
namespace {

struct NamedColor {
    const char* name;
    uint8_t r, g, b;
    bool transparent;
};

// RGB values from the historical consumer table (legacy utils.py NAMED_COLORS).
constexpr NamedColor kNamedColors[] = {
    {"black", 0, 0, 0, false},
    {"white", 255, 255, 255, false},
    {"gray", 128, 128, 128, false},
    {"light_gray", 192, 192, 192, false},
    {"dark_gray", 64, 64, 64, false},
    {"silver", 192, 192, 192, false},
    {"red", 255, 0, 0, false},
    {"crimson", 220, 20, 60, false},
    {"maroon", 128, 0, 0, false},
    {"rose", 255, 0, 128, false},
    {"pink", 255, 0, 85, false},
    {"salmon", 255, 85, 85, false},
    {"coral", 255, 64, 64, false},
    {"brown", 165, 42, 42, false},
    {"standard_brown", 139, 69, 19, false},
    {"dark_brown", 101, 67, 33, false},
    {"wood_brown", 133, 94, 66, false},
    {"tan", 210, 180, 140, false},
    {"orange", 255, 85, 0, false},
    {"gold", 255, 170, 0, false},
    {"peach", 255, 218, 185, false},
    {"bronze", 205, 127, 50, false},
    {"yellow", 255, 255, 0, false},
    {"lime", 85, 255, 0, false},
    {"green", 0, 255, 0, false},
    {"olive", 128, 128, 0, false},
    {"spring_green", 0, 255, 64, false},
    {"forest_green", 0, 212, 42, false},
    {"mint", 62, 255, 192, false},
    {"teal", 0, 255, 128, false},
    {"turquoise", 0, 255, 212, false},
    {"cyan", 0, 255, 255, false},
    {"sky_blue", 0, 128, 255, false},
    {"azure", 42, 212, 255, false},
    {"blue", 0, 0, 255, false},
    {"navy", 0, 0, 128, false},
    {"royal_blue", 65, 105, 225, false},
    {"ocean_blue", 0, 85, 255, false},
    {"indigo", 85, 0, 255, false},
    {"purple", 128, 0, 255, false},
    {"violet", 212, 0, 255, false},
    {"magenta", 255, 0, 255, false},
    {"lavender", 212, 0, 212, false},
    {"transparent", 0, 0, 0, true},
};

bool all_digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
}

bool is_hex_digit(unsigned char c) {
    return std::isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int hex_nibble(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

// Parse "#RRGGBB". Returns nullopt if not hex-shaped; throws on malformed hex digits/length.
std::optional<WireColor> try_parse_hex_color(const std::string& s) {
    if (s.size() < 1 || s[0] != '#') return std::nullopt;
    if (s.size() != 7) {
        throw PixilError(ErrorKind::Value, "Invalid hex color: " + s + " (expected \"#RRGGBB\")");
    }
    for (size_t i = 1; i < 7; ++i) {
        if (!is_hex_digit(static_cast<unsigned char>(s[i]))) {
            throw PixilError(ErrorKind::Value, "Invalid hex color: " + s + " (expected \"#RRGGBB\")");
        }
    }
    uint8_t r = static_cast<uint8_t>((hex_nibble(s[1]) << 4) | hex_nibble(s[2]));
    uint8_t g = static_cast<uint8_t>((hex_nibble(s[3]) << 4) | hex_nibble(s[4]));
    uint8_t b = static_cast<uint8_t>((hex_nibble(s[5]) << 4) | hex_nibble(s[6]));
    // Transparent sentinel on the consumer is (0,0,1). Never emit that as a real color.
    if (r == 0 && g == 0 && b == 1) return WireColor{0, 0, 0, false};
    return WireColor{r, g, b, false};
}

WireColor hsv_to_rgb(double h, double s, double v) {
    double h60 = h / 60.0;
    double h60f = std::floor(h60);
    int hi = static_cast<int>(h60f) % 6;
    double f = h60 - h60f;
    double p = v * (1 - s);
    double q = v * (1 - f * s);
    double t = v * (1 - (1 - f) * s);
    double r = 0, g = 0, b = 0;
    switch (hi) {
        case 0:
            r = v;
            g = t;
            b = p;
            break;
        case 1:
            r = q;
            g = v;
            b = p;
            break;
        case 2:
            r = p;
            g = v;
            b = t;
            break;
        case 3:
            r = p;
            g = q;
            b = v;
            break;
        case 4:
            r = t;
            g = p;
            b = v;
            break;
        default:
            r = v;
            g = p;
            b = q;
            break;
    }
    return {static_cast<uint8_t>(r * 255), static_cast<uint8_t>(g * 255), static_cast<uint8_t>(b * 255), false};
}

}  // namespace

WireColor spectral_rgb(int i) {
    i = std::clamp(i, 0, 99);
    double hue = (i * 359.9) / 99.0;
    return hsv_to_rgb(hue, 1.0, 1.0);
}

std::optional<WireColor> named_wire_color(std::string_view name) {
    std::string lower(name);
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const auto& nc : kNamedColors) {
        if (lower == nc.name) {
            return WireColor{nc.r, nc.g, nc.b, nc.transparent};
        }
    }
    return std::nullopt;
}

std::string format_color_token(WireColor c) {
    if (c.transparent) return "transparent";
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02X%02X%02X", c.r, c.g, c.b);
    return buf;
}

WireColor color_from_value(const Value& v) {
    if (v.is_float()) {
        double r = std::nearbyint(v.as_float());
        return spectral_rgb(static_cast<int>(std::clamp(r, 0.0, 99.0)));
    }
    if (v.is_integral()) {
        int64_t n = v.integral();
        if (n < 0 || n > 99) {
            throw PixilError(ErrorKind::Value, "Spectral color must be 0-99, got " + std::to_string(n));
        }
        return spectral_rgb(static_cast<int>(n));
    }
    if (v.is_str()) {
        const std::string& s = v.as_str();
        if (all_digits(s)) {
            size_t first = s.find_first_not_of('0');
            int n = first == std::string::npos ? 0 : (s.size() - first > 3 ? 1000 : std::stoi(s.substr(first)));
            if (n > 99) throw PixilError(ErrorKind::Value, "Spectral color must be 0-99, got " + s);
            return spectral_rgb(n);
        }
        if (auto hex = try_parse_hex_color(s)) return *hex;
        // try_parse_hex_color returns nullopt only when not starting with '#'.
        // Strings that look like bad hex (start with #) already threw.
        if (!s.empty() && s[0] == '#') {
            throw PixilError(ErrorKind::Value, "Invalid hex color: " + s + " (expected \"#RRGGBB\")");
        }
        if (auto named = named_wire_color(s)) return *named;
        throw PixilError(ErrorKind::Value, "Unknown named color: " + s);
    }
    throw PixilError(ErrorKind::Value, std::string("Color must be string or int, got ") + v.type_name());
}

}  // namespace pixil
