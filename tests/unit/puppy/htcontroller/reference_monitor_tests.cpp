/// @file
#include <catch2/catch_test_macros.hpp>

#include <control/reference_monitor.hpp>

namespace {

constexpr uint32_t window_ms = 50;
constexpr ReferenceMonitor::Config config {
    .vdda_min_mv = 3150,
    .vdda_max_mv = 3450,
    .restart_hold_ms = 10'000,
};

constexpr ReferenceMonitor::Input healthy { .now_ms = 0, .vdda_mv = 3300, .scan_restarts = 0 };

// Runs windows of the same input for the duration and returns the number of windows that reported
uint32_t reported_windows(ReferenceMonitor &m, ReferenceMonitor::Input in, uint32_t &now_ms, uint32_t duration_ms) {
    uint32_t reported = 0;
    const uint32_t end = now_ms + duration_ms;
    while (now_ms < end) {
        in.now_ms = now_ms;
        if (m.update(in)) {
            ++reported;
        }
        now_ms += window_ms;
    }
    return reported;
}

} // namespace

TEST_CASE("reference monitor: a healthy reference is never reported") {
    ReferenceMonitor m(config);
    uint32_t now = 0;
    CHECK(reported_windows(m, healthy, now, 60'000) == 0);
}

TEST_CASE("reference monitor: VDDA outside the window is reported at once and for as long as it lasts") {
    ReferenceMonitor m(config);
    uint32_t now = 0;
    auto in = healthy;
    SECTION("below") {
        in.vdda_mv = config.vdda_min_mv - 1;
    }
    SECTION("above") {
        in.vdda_mv = config.vdda_max_mv + 1;
    }
    SECTION("zero, as from a corrupt calibration word") {
        in.vdda_mv = 0;
    }
    CHECK(reported_windows(m, in, now, 1000) == 1000 / window_ms);
    CHECK(reported_windows(m, healthy, now, 1000) == 0);
}

TEST_CASE("reference monitor: the window edges are inside") {
    ReferenceMonitor m(config);
    auto in = healthy;
    in.vdda_mv = config.vdda_min_mv;
    CHECK_FALSE(m.update(in));
    in.vdda_mv = config.vdda_max_mv;
    CHECK_FALSE(m.update(in));
}

TEST_CASE("reference monitor: a scan restart is reported for the hold time") {
    ReferenceMonitor m(config);
    uint32_t now = 0;
    REQUIRE(reported_windows(m, healthy, now, 1000) == 0);
    auto restarted = healthy;
    restarted.scan_restarts = 1;
    const uint32_t at = now;
    // Reported from the window that saw the new count until the hold has passed, not one window longer
    CHECK(reported_windows(m, restarted, now, config.restart_hold_ms) == config.restart_hold_ms / window_ms);
    CHECK(now == at + config.restart_hold_ms);
    CHECK(reported_windows(m, restarted, now, 1000) == 0);
}

TEST_CASE("reference monitor: a restart within the hold extends it") {
    ReferenceMonitor m(config);
    uint32_t now = 0;
    auto in = healthy;
    in.scan_restarts = 1;
    REQUIRE(reported_windows(m, in, now, config.restart_hold_ms / 2) == config.restart_hold_ms / 2 / window_ms);
    in.scan_restarts = 2;
    CHECK(reported_windows(m, in, now, config.restart_hold_ms) == config.restart_hold_ms / window_ms);
    CHECK(reported_windows(m, in, now, 1000) == 0);
}

TEST_CASE("reference monitor: a restart counted before the first window is a recent restart") {
    ReferenceMonitor m(config);
    auto in = healthy;
    in.scan_restarts = 3;
    CHECK(m.update(in));
}
