#include <catch2/catch_test_macros.hpp>

#include <config.hpp>
#include <control/chamber_estimate.hpp>

namespace {

using htcontroller::config::chamber_rise_max_milli_k;
using htcontroller::config::chamber_z_gain_knots;

// The expectations follow the live table, so a refit of the gains does not change them
constexpr int32_t gain_z0 = chamber_z_gain_knots.front().y;
constexpr int32_t gain_z_max = chamber_z_gain_knots.back().y;
constexpr int32_t correction_at_cap = gain_z0 * chamber_rise_max_milli_k / 1000;
static_assert(chamber_rise_max_milli_k >= 55'000, "the scaling checks below stay under the cap");

} // namespace

TEST_CASE("chamber_correction: nothing when the bed is no warmer than the thermistor") {
    CHECK(chamber_correction_milli_c(gain_z0, 25'000, 25'000, chamber_rise_max_milli_k) == 0);
    CHECK(chamber_correction_milli_c(gain_z0, 20'000, 45'000, chamber_rise_max_milli_k) == 0);
    CHECK(chamber_correction_milli_c(gain_z0, 0, 60'000, chamber_rise_max_milli_k) == 0);
}

TEST_CASE("chamber_correction: the rise the gains were measured at gives the full correction") {
    const int32_t bed = 52'000 + chamber_rise_max_milli_k;
    CHECK(chamber_correction_milli_c(gain_z0, bed, 52'000, chamber_rise_max_milli_k) == correction_at_cap);
    CHECK(chamber_correction_milli_c(gain_z_max, bed, 52'000, chamber_rise_max_milli_k) == gain_z_max * chamber_rise_max_milli_k / 1000);
}

TEST_CASE("chamber_correction: scales linearly with the rise below the cap") {
    CHECK(chamber_correction_milli_c(gain_z0, 65'000, 45'000, chamber_rise_max_milli_k) == gain_z0 * 20); // 20 K
    CHECK(chamber_correction_milli_c(gain_z0, 100'000, 45'000, chamber_rise_max_milli_k) == gain_z0 * 55); // 55 K, the usual print
}

TEST_CASE("chamber_correction: holds at the cap") {
    CHECK(chamber_correction_milli_c(gain_z0, 115'000, 25'000, chamber_rise_max_milli_k) == correction_at_cap); // 90 K, early heat-up
    CHECK(chamber_correction_milli_c(gain_z0, 130'000, 0, chamber_rise_max_milli_k) == correction_at_cap);
}

TEST_CASE("chamber_correction: a zero gain never corrects") {
    CHECK(chamber_correction_milli_c(0, 115'000, 25'000, chamber_rise_max_milli_k) == 0);
}
