/// @file
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

/// One vertex of a piecewise-linear table: x ascending across the table, y whatever the table maps to.
struct Knot {
    uint16_t x;
    int32_t y;
};

constexpr bool knots_sorted(std::span<const Knot> knots) {
    return !knots.empty() && std::ranges::is_sorted(knots, {}, &Knot::x);
}

/// Linear interpolation between the two knots around x; the first or last y outside the table.
/// Integer arithmetic, rounding towards zero. The table must satisfy knots_sorted().
constexpr int32_t piecewise_linear(std::span<const Knot> knots, uint16_t x) {
    if (x <= knots.front().x) {
        return knots.front().y;
    }
    if (x >= knots.back().x) {
        return knots.back().y;
    }
    const auto hi = std::ranges::lower_bound(knots, x, {}, &Knot::x); // first knot with x >= the query, never the first
    const auto lo = hi - 1;
    const int64_t dx = hi->x - lo->x;
    const int64_t dy = static_cast<int64_t>(hi->y) - lo->y;
    return static_cast<int32_t>(lo->y + dy * (x - lo->x) / dx);
}
