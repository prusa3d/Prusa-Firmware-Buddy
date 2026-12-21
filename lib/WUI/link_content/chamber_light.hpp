#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace nhttp::link_content {

// Accept a single decimal percentage and use the same scale as the LCD menu.
constexpr std::optional<uint8_t> parse_chamber_light(std::string_view value) {
    if (value.empty() || value.size() > 3) {
        return std::nullopt;
    }
    unsigned percent = 0;
    for (char digit : value) {
        if (digit < '0' || digit > '9') {
            return std::nullopt;
        }
        percent = percent * 10 + (digit - '0');
    }
    if (percent > 100) {
        return std::nullopt;
    }
    return percent * 255 / 100;
}

constexpr unsigned chamber_light_percent(uint8_t brightness) {
    // Round to the nearest percent so a written percentage reads back unchanged.
    return (brightness * 100 + 127) / 255;
}

} // namespace nhttp::link_content
