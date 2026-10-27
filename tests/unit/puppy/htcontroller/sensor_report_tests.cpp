/// @file
#include <catch2/catch_test_macros.hpp>

#include <control/sensor_report.hpp>

namespace {

constexpr uint32_t window_ms = 50;
constexpr SensorReport::Config config {
    .raise_ms = 2000,
    .hold_ms = 30'000,
};

// Runs windows of the same state for the duration and returns the number of windows that reported
uint32_t reported_windows(SensorReport &r, bool sensor_bad, uint32_t &now_ms, uint32_t duration_ms) {
    uint32_t reported = 0;
    const uint32_t end = now_ms + duration_ms;
    while (now_ms < end) {
        if (r.update(sensor_bad, now_ms)) {
            ++reported;
        }
        now_ms += window_ms;
    }
    return reported;
}

} // namespace

TEST_CASE("sensor report: a good sensor is never reported") {
    SensorReport r(config);
    uint32_t now = 0;
    CHECK(reported_windows(r, false, now, 60'000) == 0);
}

TEST_CASE("sensor report: a fault is reported once it has lasted the raise time") {
    SensorReport r(config);
    uint32_t now = 0;
    REQUIRE(reported_windows(r, false, now, 1000) == 0);
    const uint32_t bad_from = now;
    // Nothing for raise_ms, then every window; the window at exactly raise_ms is the first reported
    CHECK(reported_windows(r, true, now, config.raise_ms) == 0);
    CHECK(now == bad_from + config.raise_ms);
    CHECK(reported_windows(r, true, now, 10'000) == 10'000 / window_ms);
}

TEST_CASE("sensor report: a drop-out shorter than the raise time is not reported") {
    SensorReport r(config);
    uint32_t now = 0;
    for (int i = 0; i < 20; ++i) {
        CHECK(reported_windows(r, true, now, config.raise_ms - window_ms) == 0);
        CHECK(reported_windows(r, false, now, 3000) == 0);
    }
}

TEST_CASE("sensor report: a reported fault stays reported for the hold time after the last bad window") {
    SensorReport r(config);
    uint32_t now = 0;
    REQUIRE(reported_windows(r, true, now, config.raise_ms + window_ms) == 1);
    const uint32_t last_bad = now - window_ms;
    // Reported until the last bad window is hold_ms old, not one window longer
    CHECK(reported_windows(r, false, now, config.hold_ms - window_ms) == (config.hold_ms - window_ms) / window_ms);
    CHECK(now == last_bad + config.hold_ms);
    CHECK(reported_windows(r, false, now, 1000) == 0);
}

TEST_CASE("sensor report: drop-outs within the hold keep one report going") {
    SensorReport r(config);
    uint32_t now = 0;
    REQUIRE(reported_windows(r, true, now, config.raise_ms + window_ms) == 1);
    // A flapping connector: one bad window every few seconds, well inside the hold
    for (int i = 0; i < 50; ++i) {
        CHECK(reported_windows(r, false, now, 3000) == 3000 / window_ms);
        CHECK(reported_windows(r, true, now, window_ms) == 1);
    }
    // Clears hold_ms after the last of them
    CHECK(reported_windows(r, false, now, config.hold_ms) == config.hold_ms / window_ms - 1);
    CHECK(reported_windows(r, false, now, 1000) == 0);
}

TEST_CASE("sensor report: a fault that outlasts the hold is reported throughout") {
    SensorReport r(config);
    uint32_t now = 0;
    REQUIRE(reported_windows(r, true, now, config.raise_ms) == 0);
    CHECK(reported_windows(r, true, now, 2 * config.hold_ms) == 2 * config.hold_ms / window_ms);
}

TEST_CASE("sensor report: a run of bad windows is counted from its first window, not from the first good one") {
    SensorReport r(config);
    uint32_t now = 0;
    // Bad from the very first window: reported at raise_ms
    CHECK(reported_windows(r, true, now, config.raise_ms) == 0);
    CHECK(r.update(true, now));
}
