#include <catch2/catch_test_macros.hpp>

#include <control/heater_monitor.hpp>

#include <cstdint>
#include <limits>

namespace {

constexpr uint32_t window_ms = 50;
constexpr HeaterMonitor::Config config {
    .no_load_min_duty_permille = 250,
    .load_present_mw = 5000,
    .no_load_hold_ms = 2000,
    .stuck_rail_ma = 3000,
    .stuck_hold_ms = 3000,
    .no_rise_min_power_mw = 200'000,
    .no_rise_min_milli_k = 2000,
    .no_rise_hold_ms = 120'000,
    .retry_ms = 30'000,
};

// A healthy window: the heater at a third of the duty draws 100 W, the fans 1 A, the ribs 15 K over the chamber
constexpr HeaterMonitor::Input healthy {
    .now_ms = 0,
    .duty_ran = 333,
    .power_mw = 100'000,
    .rail_ma = 5000,
    .have_measurement = true,
    .rail_enabled = true,
    .hw_latch_active = false,
    .ribs_valid = true,
    .ribs_milli_c = 60'000,
    .chamber_valid = true,
    .chamber_milli_c = 45'000,
};

// Feeds the same window at now_ms and every window up to now_ms + span_ms and returns the faults of the last one.
// Counts windows rather than comparing times, so that a span across the uint32_t wrap works.
HeaterMonitor::Faults run(HeaterMonitor &m, HeaterMonitor::Input in, uint32_t &now_ms, uint32_t span_ms) {
    HeaterMonitor::Faults faults {};
    for (uint32_t windows = span_ms / window_ms + 1; windows > 0; --windows, now_ms += window_ms) {
        in.now_ms = now_ms;
        faults = m.update(in);
    }
    return faults;
}

// Feeds the window that completes a hold started at the first window
HeaterMonitor::Faults run_one(HeaterMonitor &m, const HeaterMonitor::Input &in, uint32_t &now_ms) {
    return run(m, in, now_ms, 0);
}

bool any(const HeaterMonitor::Faults &f) {
    return f.no_load || f.heater_stuck || f.no_rise;
}

bool only_no_load(const HeaterMonitor::Faults &f) {
    return f.no_load && !f.heater_stuck && !f.no_rise;
}

bool only_heater_stuck(const HeaterMonitor::Faults &f) {
    return !f.no_load && f.heater_stuck && !f.no_rise;
}

bool only_no_rise(const HeaterMonitor::Faults &f) {
    return !f.no_load && !f.heater_stuck && f.no_rise;
}

} // namespace

TEST_CASE("heater monitor: a healthy heater is never reported") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    CHECK_FALSE(any(run(m, healthy, now, 600'000)));
}

TEST_CASE("heater monitor: no load fires exactly at the hold") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 1000;
    in.rail_ma = 1000;
    CHECK_FALSE(any(run(m, in, now, config.no_load_hold_ms - window_ms)));
    CHECK(only_no_load(run_one(m, in, now)));
}

TEST_CASE("heater monitor: no load is judged from the minimum duty and below the load threshold") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.duty_ran = config.no_load_min_duty_permille;
    in.power_mw = config.load_present_mw - 1;
    CHECK(only_no_load(run(m, in, now, config.no_load_hold_ms)));
}

TEST_CASE("heater monitor: no load is not judged below the minimum duty, with the latch or without a baseline") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 0;

    SECTION("below the minimum duty") {
        in.duty_ran = config.no_load_min_duty_permille - 1;
    }
    SECTION("the hardware latch holds the rail down") {
        in.hw_latch_active = true;
    }
    SECTION("no baseline yet") {
        in.have_measurement = false;
    }
    CHECK_FALSE(run(m, in, now, 10'000).no_load);
}

TEST_CASE("heater monitor: the load threshold itself is a load") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = config.load_present_mw;
    CHECK_FALSE(any(run(m, in, now, 10'000)));
}

TEST_CASE("heater monitor: no load starts over when power returns") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 0;
    run(m, in, now, 1500);
    run_one(m, healthy, now);
    CHECK_FALSE(run(m, in, now, config.no_load_hold_ms - window_ms).no_load);
    CHECK(run_one(m, in, now).no_load);
}

TEST_CASE("heater monitor: the hold works across the wrap of the time") {
    HeaterMonitor m(config);
    constexpr uint32_t before_wrap_ms = 500;
    uint32_t now = std::numeric_limits<uint32_t>::max() - 1000;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 0;
    CHECK_FALSE(run(m, in, now, before_wrap_ms).no_load);
    CHECK_FALSE(run(m, in, now, config.no_load_hold_ms - before_wrap_ms - 2 * window_ms).no_load);
    CHECK(run_one(m, in, now).no_load);
}

TEST_CASE("heater monitor: a stuck heater fires at duty 0 above the rail threshold exactly at the hold") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.duty_ran = 0;
    in.power_mw = 0; // the baseline has absorbed it
    in.rail_ma = config.stuck_rail_ma + 1;
    CHECK_FALSE(any(run(m, in, now, config.stuck_hold_ms - window_ms)));
    CHECK(only_heater_stuck(run_one(m, in, now)));
}

TEST_CASE("heater monitor: fans alone, a running duty or a disabled rail are not a stuck heater") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.duty_ran = 0;
    in.rail_ma = 10'000;

    SECTION("the fans' draw") {
        in.rail_ma = config.stuck_rail_ma;
    }
    SECTION("the duty runs") {
        in.duty_ran = 1;
    }
    SECTION("the rail is off") {
        in.rail_enabled = false;
    }
    CHECK_FALSE(run(m, in, now, 10'000).heater_stuck);
}

TEST_CASE("heater monitor: a start transient shorter than the hold is not a stuck heater") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.duty_ran = 0;
    in.rail_ma = 8000;
    CHECK_FALSE(run(m, in, now, 2000).heater_stuck);
    in.rail_ma = 1000;
    CHECK_FALSE(run_one(m, in, now).heater_stuck);
    in.rail_ma = 8000;
    CHECK_FALSE(run(m, in, now, 2000).heater_stuck);
}

TEST_CASE("heater monitor: no rise fires exactly at the hold at power with the ribs at the chamber air") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = config.no_rise_min_power_mw;
    in.ribs_milli_c = in.chamber_milli_c + config.no_rise_min_milli_k - 1;
    CHECK_FALSE(any(run(m, in, now, config.no_rise_hold_ms - window_ms)));
    CHECK(only_no_rise(run_one(m, in, now)));
}

TEST_CASE("heater monitor: no rise is not judged below the minimum power or with an invalid reading") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.ribs_milli_c = in.chamber_milli_c - 2600;

    SECTION("below the minimum power") {
        in.power_mw = config.no_rise_min_power_mw - 1;
    }
    SECTION("ribs invalid") {
        in.power_mw = 300'000;
        in.ribs_valid = false;
    }
    SECTION("chamber invalid") {
        in.power_mw = 300'000;
        in.chamber_valid = false;
    }
    CHECK_FALSE(run(m, in, now, 600'000).no_rise);
}

TEST_CASE("heater monitor: a low-power window resets the no-rise hold") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 300'000;
    in.ribs_milli_c = in.chamber_milli_c;
    run(m, in, now, 100'000);
    in.power_mw = 100'000;
    run_one(m, in, now);
    in.power_mw = 300'000;
    CHECK_FALSE(run(m, in, now, config.no_rise_hold_ms - window_ms).no_rise);
    CHECK(run_one(m, in, now).no_rise);
}

TEST_CASE("heater monitor: a normal rise is not reported") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 320'000;
    in.ribs_milli_c = in.chamber_milli_c + config.no_rise_min_milli_k;
    CHECK_FALSE(any(run(m, in, now, 600'000)));
}

TEST_CASE("heater monitor: no load clears after the retry time and comes back at the hold") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = 0;
    CHECK(only_no_load(run(m, in, now, config.no_load_hold_ms)));
    // The held heater runs no duty, so nothing is judged
    HeaterMonitor::Input held = in;
    held.duty_ran = 0;
    held.rail_ma = 1000;
    CHECK(only_no_load(run(m, held, now, config.retry_ms - 2 * window_ms)));
    CHECK_FALSE(any(run_one(m, held, now)));
    CHECK_FALSE(any(run(m, in, now, config.no_load_hold_ms - window_ms)));
    CHECK(only_no_load(run_one(m, in, now)));
}

TEST_CASE("heater monitor: no rise stays reported while the condition holds") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.power_mw = config.no_rise_min_power_mw;
    in.ribs_milli_c = in.chamber_milli_c;
    CHECK(only_no_rise(run(m, in, now, config.no_rise_hold_ms + config.retry_ms)));
}

TEST_CASE("heater monitor: a stuck heater stays reported while the condition holds") {
    HeaterMonitor m(config);
    uint32_t now = 0;
    HeaterMonitor::Input in = healthy;
    in.duty_ran = 0;
    in.power_mw = 0;
    in.rail_ma = config.stuck_rail_ma + 1;
    CHECK(only_heater_stuck(run(m, in, now, config.stuck_hold_ms + config.retry_ms)));
}
