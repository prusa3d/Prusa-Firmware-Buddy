#include <feature/tool_offset_calibration/nozzle_cleaner_temperatures.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using tool_offset_calibration::nozzle_cleaner_temperatures;

namespace {

constexpr int16_t z_probing_limit = 150;

struct Filament {
    const char *name;
    int16_t nozzle_temp;
    int16_t preheat_temp;
};

void check(const Filament &filament, int16_t expected_deep_clean, int16_t expected_z_probing) {
    INFO(filament.name);
    const auto temps = nozzle_cleaner_temperatures(filament.nozzle_temp, filament.preheat_temp, z_probing_limit);
    CHECK(temps.deep_clean == expected_deep_clean);
    CHECK(temps.z_probing == expected_z_probing);
}

} // namespace

TEST_CASE("nozzle_cleaner_temperatures: the wipe runs at the preheat temperature", "[tool_offset_calibration]") {
    // Nozzle and preheat temperatures of the filament presets of an INDX printer
    check({ "PLA", 215, 170 }, 170, 150);
    check({ "PETG", 230, 170 }, 170, 150);
    check({ "FLEX", 240, 170 }, 170, 150);
    check({ "PC", 275, 230 }, 230, 150);
    check({ "PA", 285, 260 }, 260, 150);
    check({ "PVA", 210, 160 }, 160, 150);
}

TEST_CASE("nozzle_cleaner_temperatures: Z is probed no hotter than the limit", "[tool_offset_calibration]") {
    for (const int16_t preheat_temp : { 150, 151, 170, 230, 260, 300 }) {
        CHECK(nozzle_cleaner_temperatures(300, preheat_temp, z_probing_limit).z_probing == z_probing_limit);
    }
}

TEST_CASE("nozzle_cleaner_temperatures: a preheat temperature below the limit", "[tool_offset_calibration]") {
    // Z is probed at the preheat temperature, the wipe still runs where the filament is soft
    check({ "preheat below the limit", 215, 120 }, 150, 120);

    // The filament is never heated above what it prints at
    check({ "printing below the limit", 130, 100 }, 130, 100);
}

TEST_CASE("nozzle_cleaner_temperatures: the wipe is no hotter than the purge", "[tool_offset_calibration]") {
    check({ "preheat above printing", 200, 220 }, 200, 150);

    // The probing is hotter than the purge here, and the wipe goes with the probing
    check({ "printing below the probing", 120, 170 }, 150, 150);
}

TEST_CASE("nozzle_cleaner_temperatures: the wipe is between the purge and the probing", "[tool_offset_calibration]") {
    for (int16_t nozzle_temp = 100; nozzle_temp <= 300; nozzle_temp += 5) {
        for (int16_t preheat_temp = 100; preheat_temp <= 300; preheat_temp += 5) {
            CAPTURE(nozzle_temp, preheat_temp);
            const auto temps = nozzle_cleaner_temperatures(nozzle_temp, preheat_temp, z_probing_limit);
            CHECK(temps.z_probing == std::min(preheat_temp, z_probing_limit));
            CHECK(temps.deep_clean >= temps.z_probing);
            CHECK(temps.deep_clean <= std::max(nozzle_temp, temps.z_probing));
        }
    }
}
