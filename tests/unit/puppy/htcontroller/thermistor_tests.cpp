/// @file
#include <catch2/catch_test_macros.hpp>

#include <config.hpp>
#include <control/thermistor.hpp>

#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <variant>

namespace {

using namespace htcontroller::config;

constexpr uint16_t raw_of(uint32_t ntc_ohm, const NtcConfig &config) {
    const auto pullup_ohm = static_cast<uint32_t>(config.pullup_ohm);
    return static_cast<uint16_t>((uint64_t { adc_full_scale } * ntc_ohm + (ntc_ohm + pullup_ohm) / 2) / (ntc_ohm + pullup_ohm));
}

int32_t milli_c_at(uint32_t ntc_ohm, const NtcConfig &config) {
    const uint16_t raw = raw_of(ntc_ohm, config);
    Thermistor thermistor("TEST", &raw, config);
    thermistor.update();
    const auto milli_c = thermistor.milli_celsius();
    REQUIRE(milli_c.has_value());
    return *milli_c;
}

/// The difference to the expected temperature, so a failed CHECK prints it
int32_t error_milli_k(uint32_t ntc_ohm, const NtcConfig &config, int32_t expected_milli_c) {
    return std::abs(milli_c_at(ntc_ohm, config) - expected_milli_c);
}

} // namespace

TEST_CASE("thermistor: the chamber sensor follows the maker's R/T table") {
    // Semitec 104NT-4-R025H42G, R/T table of the Semitec NT series datasheet. The old assumed beta reads 1.4 K low
    // at 60 C. Below the B25/85 fit point the beta model reads up to 0.3 K low.
    CHECK(error_milli_k(50'900, ntc_chamber, 40'000) <= 300);
    CHECK(error_milli_k(22'480, ntc_chamber, 60'000) <= 300);
    CHECK(error_milli_k(10'800, ntc_chamber, 80'000) <= 300);
    CHECK(error_milli_k(9'094, ntc_chamber, 85'000) <= 100);
    // Past the fit point the beta model drifts, 0.4 K at 100 C; the chamber never gets there.
    CHECK(error_milli_k(5'569, ntc_chamber, 100'000) <= 600);
}

TEST_CASE("thermistor: every channel reads 25 C at the nominal resistance") {
    // Checks the nominal resistance and the pull-up only: at R25 the beta term is zero.
    for (const NtcConfig &config : { ntc_chamber, ntc_heater_outlet, ntc_heater_ribs }) {
        CHECK(error_milli_k(100'000, config, 25'000) <= 100);
    }
}

TEST_CASE("thermistor: a node at a rail is a fault, not a temperature") {
    uint16_t raw = 0;
    Thermistor thermistor("TEST", &raw, ntc_chamber);
    CHECK(std::holds_alternative<Thermistor::NoData>(thermistor.reading()));

    raw = ntc_open_raw;
    thermistor.update();
    CHECK(std::holds_alternative<Thermistor::Open>(thermistor.reading()));
    CHECK_FALSE(thermistor.milli_celsius().has_value());

    raw = ntc_open_raw - 1;
    thermistor.update();
    CHECK(std::holds_alternative<Thermistor::Measurement>(thermistor.reading()));

    raw = ntc_short_raw;
    thermistor.update();
    CHECK(std::holds_alternative<Thermistor::Shorted>(thermistor.reading()));
    CHECK_FALSE(thermistor.milli_celsius().has_value());

    raw = ntc_short_raw + 1;
    thermistor.update();
    CHECK(std::holds_alternative<Thermistor::Measurement>(thermistor.reading()));
}
