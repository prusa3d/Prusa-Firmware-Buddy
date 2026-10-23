#include <catch2/catch_test_macros.hpp>

#include <control/fan_monitor.hpp>

#include <optional>

namespace {

constexpr uint32_t window_ms = 50;
constexpr FanMonitor::Config config {
    .self_start_permille = 100,
    .min_rpm = 300,
    .spinup_ms = 3000,
    .hold_ms = 2000,
};
constexpr uint32_t spinup_and_hold_ms = config.spinup_ms + config.hold_ms;

constexpr FanMonitor::Input turning { .now_ms = 0, .duty = 1000, .rpm = 3350, .powered = true };
constexpr FanMonitor::Input stalled { .now_ms = 0, .duty = 1000, .rpm = 0, .powered = true };

// Runs windows of the same input for the duration and returns the time of the first report, if any
std::optional<uint32_t> run(FanMonitor &m, FanMonitor::Input in, uint32_t &now_ms, uint32_t duration_ms) {
    const uint32_t end = now_ms + duration_ms;
    while (now_ms < end) {
        in.now_ms = now_ms;
        if (m.update(in)) {
            return now_ms;
        }
        now_ms += window_ms;
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("fan monitor: a turning fan is never reported") {
    FanMonitor m(config);
    uint32_t now = 0;
    CHECK_FALSE(run(m, turning, now, 60'000));
}

TEST_CASE("fan monitor: a stalled fan is reported after the spin-up and the hold") {
    FanMonitor m(config);
    uint32_t now = 0;
    CHECK(run(m, stalled, now, 60'000) == spinup_and_hold_ms);
}

TEST_CASE("fan monitor: a fan is not judged below the self-start duty or without power") {
    FanMonitor m(config);
    uint32_t now = 0;
    SECTION("below self start") {
        auto in = stalled;
        in.duty = config.self_start_permille - 1;
        CHECK_FALSE(run(m, in, now, 60'000));
    }
    SECTION("unpowered") {
        auto in = stalled;
        in.powered = false;
        CHECK_FALSE(run(m, in, now, 60'000));
    }
}

TEST_CASE("fan monitor: a break in the command restarts the spin-up") {
    FanMonitor m(config);
    uint32_t now = 0;
    REQUIRE_FALSE(run(m, stalled, now, spinup_and_hold_ms - window_ms));
    auto off = stalled;
    off.duty = 0;
    REQUIRE_FALSE(run(m, off, now, 100));
    const uint32_t restart = now;
    CHECK(run(m, stalled, now, 60'000) == restart + spinup_and_hold_ms);
}

TEST_CASE("fan monitor: a fan that stops mid-run is reported after the hold alone") {
    FanMonitor m(config);
    uint32_t now = 0;
    REQUIRE_FALSE(run(m, turning, now, 10'000));
    const uint32_t stop = now;
    CHECK(run(m, stalled, now, 60'000) == stop + config.hold_ms);
}

TEST_CASE("fan monitor: a fan that turns again clears the count") {
    FanMonitor m(config);
    uint32_t now = 0;
    REQUIRE_FALSE(run(m, turning, now, 10'000));
    REQUIRE_FALSE(run(m, stalled, now, config.hold_ms - window_ms));
    REQUIRE_FALSE(run(m, turning, now, 1000));
    const uint32_t stop = now;
    CHECK(run(m, stalled, now, 60'000) == stop + config.hold_ms);
}
