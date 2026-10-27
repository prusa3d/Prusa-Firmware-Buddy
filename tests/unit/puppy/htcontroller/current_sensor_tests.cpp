/// @file
#include <catch2/catch_test_macros.hpp>

#include <control/current_sensor.hpp>

namespace {

constexpr ShuntConfig config {
    .uv_per_a = 198'000, // 198 uV per mA, so a raw step converts to a round number of mA
    .rail_mv = 24000,
    .rezero_settle_windows = 20,
};

// The ADC channel the sensor reads through its pointers; raw 1000 at 3300 mV is 805'860 uV = 4070 mA
struct Channel {
    uint16_t raw { 0 };
    uint16_t min { 0 };
    uint16_t max { 0 };
    uint32_t vdda_mv { 3300 };

    void set(uint16_t value) { raw = min = max = value; }
};

constexpr uint16_t fans_raw = 100; // ~407 mA: the fans alone
constexpr uint16_t fans_low_raw = 50; // the fans at a lower duty
constexpr uint16_t heating_raw = 3000; // ~12.2 A: the heater on top of the fans

int32_t ma_of(uint16_t raw) {
    const uint32_t uv = static_cast<uint32_t>((static_cast<uint64_t>(raw) * 3300ULL * 1000ULL) / 4095ULL);
    return static_cast<int32_t>(uv) / static_cast<int32_t>(config.uv_per_a / 1000U);
}

} // namespace

TEST_CASE("current sensor: the baseline is captured at the first window at duty 0") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    CHECK_FALSE(s.is_zeroed());
    ch.set(fans_raw);
    s.update(0);
    CHECK(s.is_zeroed());
    CHECK(s.baseline_ma() == ma_of(fans_raw));
    CHECK(s.rail_ma() == ma_of(fans_raw));
    CHECK(s.heater_ma() == 0);
}

TEST_CASE("current sensor: the baseline is frozen while the heater runs and subtracted from the reading") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    ch.set(fans_raw);
    s.update(0);
    ch.set(heating_raw);
    for (int i = 0; i < 100; ++i) {
        s.update(500);
    }
    CHECK(s.baseline_ma() == ma_of(fans_raw));
    CHECK(s.rail_ma() == ma_of(heating_raw));
    CHECK(s.heater_ma() == ma_of(heating_raw) - ma_of(fans_raw));
    CHECK(s.heater_max_ma() == s.heater_ma());
}

TEST_CASE("current sensor: at duty 0 the baseline follows a step slowly") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    ch.set(fans_low_raw);
    s.update(0);
    ch.set(fans_raw);
    s.update(0);
    // One eighth of the way after one window, so a transient is not the new baseline
    CHECK(s.baseline_ma() > ma_of(fans_low_raw));
    CHECK(s.baseline_ma() < ma_of(fans_low_raw) + (ma_of(fans_raw) - ma_of(fans_low_raw)) / 4);
    for (int i = 0; i < 100; ++i) {
        s.update(0);
    }
    // The integer follow settles one count under the step
    CHECK(s.baseline_ma() >= ma_of(fans_raw) - 1);
    CHECK(s.baseline_ma() <= ma_of(fans_raw));
}

TEST_CASE("current sensor: a fan change while heating makes the baseline stale until re-captured after the settle") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    ch.set(fans_raw);
    s.update(0);
    ch.set(heating_raw);
    s.update(500);
    REQUIRE(s.is_zeroed());

    s.fans_changed();
    CHECK_FALSE(s.is_zeroed());
    // The fans now draw less and the heater is paused: the readings keep using the old baseline meanwhile
    ch.set(fans_low_raw);
    for (uint16_t i = 0; i < config.rezero_settle_windows - 1; ++i) {
        s.update(0);
        CHECK_FALSE(s.is_zeroed());
        CHECK(s.baseline_ma() == ma_of(fans_raw));
    }
    // The settle has passed at this window: captured anew, as a snapshot rather than through the slow follow
    s.update(0);
    CHECK(s.is_zeroed());
    CHECK(s.baseline_ma() == ma_of(fans_low_raw));
    CHECK(s.heater_ma() == 0);
}

TEST_CASE("current sensor: the settle passes while the heater runs, the capture still waits for duty 0") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    ch.set(fans_raw);
    s.update(0);
    s.fans_changed();
    ch.set(heating_raw);
    for (int i = 0; i < 2 * config.rezero_settle_windows; ++i) {
        s.update(500);
        CHECK_FALSE(s.is_zeroed());
    }
    ch.set(fans_low_raw);
    s.update(0);
    CHECK(s.is_zeroed());
    CHECK(s.baseline_ma() == ma_of(fans_low_raw));
}

TEST_CASE("current sensor: a second fan change restarts the settle") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    ch.set(fans_raw);
    s.update(0);
    s.fans_changed();
    for (uint16_t i = 0; i < config.rezero_settle_windows / 2; ++i) {
        s.update(0);
    }
    s.fans_changed();
    for (uint16_t i = 0; i < config.rezero_settle_windows - 1; ++i) {
        s.update(0);
        CHECK_FALSE(s.is_zeroed());
    }
    s.update(0);
    CHECK(s.is_zeroed());
}

TEST_CASE("current sensor: a dead reference still shows the rail current, a bit high") {
    Channel ch;
    CurrentSensor s(&ch.raw, &ch.min, &ch.max, &ch.vdda_mv, config);
    ch.set(heating_raw);
    s.update(0);
    const int32_t nominal_ma = s.rail_ma();
    ch.vdda_mv = 0;
    s.update(0);
    CHECK(s.rail_ma() > nominal_ma);
    CHECK(s.rail_ma() < nominal_ma * 11 / 10);
}
