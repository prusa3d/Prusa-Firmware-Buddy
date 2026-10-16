#include <catch2/catch_test_macros.hpp>

#include <array>
#include <config.hpp>
#include <control/piecewise_linear.hpp>

namespace {

using htcontroller::config::chamber_z_gain_knots;

// A table with a flat, a falling and a rising segment, for the interpolation arithmetic
constexpr auto mixed_knots = std::to_array<Knot>({
    { 0, 10'800 },
    { 8, 10'800 },
    { 40, 7'000 },
    { 110, 5'200 },
    { 205, 6'200 },
    { 245, 4'600 },
    { 360, 3'900 },
});
static_assert(knots_sorted(mixed_knots));

} // namespace

TEST_CASE("piecewise_linear: every knot of the chamber Z gain table returns its own value") {
    for (const Knot &k : chamber_z_gain_knots) {
        CHECK(piecewise_linear(chamber_z_gain_knots, k.x) == k.y);
    }
}

TEST_CASE("piecewise_linear: the chamber Z gain table clamps beyond its ends") {
    CHECK(piecewise_linear(chamber_z_gain_knots, 0) == chamber_z_gain_knots.front().y);
    CHECK(piecewise_linear(chamber_z_gain_knots, static_cast<uint16_t>(chamber_z_gain_knots.back().x + 1)) == chamber_z_gain_knots.back().y);
    CHECK(piecewise_linear(chamber_z_gain_knots, 0xFFFF) == chamber_z_gain_knots.back().y);
}

TEST_CASE("piecewise_linear: interpolates inside a segment") {
    CHECK(piecewise_linear(mixed_knots, 24) == 8'900); // halfway between 8 and 40
    CHECK(piecewise_linear(mixed_knots, 157) == 5'694); // 110 -> 205 rises by 1000 over 95 mm, rounded towards zero
    CHECK(piecewise_linear(mixed_knots, 300) == 4'266); // 4600 - 700 * 55 / 115 = 4265.2, truncated towards 4600
}

TEST_CASE("piecewise_linear: a flat segment is constant") {
    for (uint16_t z = 0; z <= 8; ++z) {
        CHECK(piecewise_linear(mixed_knots, z) == 10'800);
    }
}

TEST_CASE("piecewise_linear: clamps before the first knot and handles negative slopes") {
    constexpr auto knots = std::to_array<Knot>({ { 100, -2'000 }, { 200, 2'000 } });
    CHECK(piecewise_linear(knots, 0) == -2'000);
    CHECK(piecewise_linear(knots, 150) == 0);
    CHECK(piecewise_linear(knots, 125) == -1'000);
}

TEST_CASE("piecewise_linear: a single knot is a constant") {
    constexpr auto knots = std::to_array<Knot>({ { 50, 7 } });
    CHECK(piecewise_linear(knots, 0) == 7);
    CHECK(piecewise_linear(knots, 50) == 7);
    CHECK(piecewise_linear(knots, 1000) == 7);
}

TEST_CASE("knots_sorted") {
    CHECK(knots_sorted(chamber_z_gain_knots));
    CHECK(knots_sorted(std::to_array<Knot>({ { 1, 0 }, { 1, 5 } }))); // equal x is allowed; lower_bound returns the first knot with x >= the query
    CHECK_FALSE(knots_sorted(std::to_array<Knot>({ { 2, 0 }, { 1, 0 } })));
    CHECK_FALSE(knots_sorted(std::span<const Knot> {}));
}
