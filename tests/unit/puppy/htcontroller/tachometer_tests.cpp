#include <catch2/catch_test_macros.hpp>

#include <control/tachometer.hpp>

#include <cstdint>
#include <limits>

namespace {

// 2 pulses per revolution at 125 kHz, 300 us holdoff (37.5 ticks, rounded up to 38), stopped after 500 ms without an edge
constexpr TachometerConfig config { 2, 125'000, 300, 500 };
constexpr uint16_t holdoff_ticks = 38;

// 1250 ticks = 10 ms per pulse = 50 Hz = 3000 rpm at 2 pulses per revolution
constexpr uint16_t period_ticks = 1250;
constexpr uint32_t period_rpm = 3000;

constexpr uint32_t max_ms = std::numeric_limits<uint32_t>::max();

// Feeds n edges a fixed period apart, starting from the capture value `first`, and advances the clock with them
void edges(Tachometer &t, uint16_t first, uint16_t period, unsigned n, uint32_t &now_ms) {
    uint16_t capture = first;
    for (unsigned i = 0; i < n; ++i) {
        t.on_capture_isr(capture, now_ms);
        capture = static_cast<uint16_t>(capture + period);
        now_ms += 10;
    }
}

} // namespace

TEST_CASE("tachometer: a steady period gives the rpm") {
    Tachometer t(config);
    uint32_t now = 0;
    edges(t, 0, period_ticks, 11, now);
    t.update(now);
    CHECK(t.rpm() == period_rpm);
    CHECK(t.edges() == 11);
    CHECK(t.rejects() == 0);
}

TEST_CASE("tachometer: the rpm keeps the resolution of the period") {
    Tachometer t(config);
    uint32_t now = 0;
    edges(t, 0, 1300, 2, now);
    t.update(now);
    CHECK(t.rpm() == 2884); // 7.5e6 / 2600 = 2884.6
}

TEST_CASE("tachometer: one edge alone measures nothing") {
    Tachometer t(config);
    t.on_capture_isr(1234, 0);
    t.update(10);
    CHECK(t.rpm() == 0);
}

TEST_CASE("tachometer: the periods of a window are averaged") {
    Tachometer t(config);
    uint32_t now = 0;
    t.on_capture_isr(0, now);
    t.on_capture_isr(1000, now += 8);
    t.on_capture_isr(2500, now += 12); // 1000 then 1500: a mean of 1250
    t.update(now);
    CHECK(t.rpm() == period_rpm);
}

TEST_CASE("tachometer: an edge inside the holdoff is rejected and the reference stays") {
    Tachometer t(config);
    uint32_t now = 0;
    t.on_capture_isr(0, now);
    t.on_capture_isr(1250, now += 10);
    t.on_capture_isr(1275, now); // 200 us after the last good edge: a glitch
    t.on_capture_isr(2500, now += 10); // measured from 1250, not from the glitch
    t.update(now);
    CHECK(t.rpm() == period_rpm);
    CHECK(t.rejects() == 1);
    CHECK(t.edges() == 4);
}

TEST_CASE("tachometer: the holdoff ends exactly at its rounded-up tick count") {
    Tachometer t(config);
    t.on_capture_isr(0, 0);
    t.on_capture_isr(holdoff_ticks - 1, 0);
    t.on_capture_isr(holdoff_ticks, 0);
    t.update(0);
    CHECK(t.rejects() == 1);
    CHECK(t.rpm() == 60 * config.tick_hz / (holdoff_ticks * config.pulses_per_rev));
}

TEST_CASE("tachometer: a zero period without a holdoff reads 0 instead of dividing by zero") {
    constexpr TachometerConfig no_holdoff { 2, 125'000, 0, 500 };
    Tachometer t(no_holdoff);
    t.on_capture_isr(100, 0);
    t.on_capture_isr(100, 0);
    t.update(0);
    CHECK(t.rpm() == 0);
}

TEST_CASE("tachometer: a period across the counter wrap is measured") {
    Tachometer t(config);
    uint32_t now = 0;
    edges(t, 65000, period_ticks, 4, now); // 65000, 714, 1964, 3214
    t.update(now);
    CHECK(t.rpm() == period_rpm);
}

TEST_CASE("tachometer: no edges keeps the rpm for the stale time, then reads stopped") {
    Tachometer t(config);
    uint32_t start = 0;
    SECTION("from time 0") {}
    SECTION("across the time wrap") {
        start = max_ms - 600; // the stale time ends exactly at the wrap
    }
    uint32_t now = start;
    edges(t, 0, period_ticks, 11, now);
    const uint32_t last_edge = now - 10;
    t.update(now);
    REQUIRE(t.rpm() == period_rpm);

    t.update(last_edge + config.stale_ms);
    CHECK(t.rpm() == period_rpm);
    t.update(last_edge + config.stale_ms + 1);
    CHECK(t.rpm() == 0);

    // The next edge after a stop starts a new reference: the first one measures nothing
    uint32_t later = last_edge + config.stale_ms + 100;
    t.on_capture_isr(30000, later);
    t.update(later);
    CHECK(t.rpm() == 0);
    t.on_capture_isr(31250, later += 10);
    t.update(later);
    CHECK(t.rpm() == period_rpm);
}

TEST_CASE("tachometer: rejected edges do not keep a stopped fan alive") {
    Tachometer t(config);
    uint32_t now = 0;
    edges(t, 0, period_ticks, 3, now); // the reference sits at 2500
    const uint32_t last_edge = now - 10;
    t.update(now);
    REQUIRE(t.rpm() == period_rpm);

    for (uint32_t ms = 100; ms <= config.stale_ms; ms += 100) {
        t.on_capture_isr(2500 + holdoff_ticks - 1, last_edge + ms);
        t.update(last_edge + ms);
    }
    REQUIRE(t.rejects() == 5);
    t.update(last_edge + config.stale_ms + 1);
    CHECK(t.rpm() == 0);
}

TEST_CASE("tachometer: an edge exactly at the stale time is still a period") {
    Tachometer t(config);
    uint32_t now = 0;
    edges(t, 0, period_ticks, 3, now); // the reference sits at 2500
    const uint32_t last_edge = now - 10;
    t.update(now);
    REQUIRE(t.rpm() == period_rpm);

    // 500 ms = 62500 ticks: the slowest period that is measured, 60 rpm
    t.on_capture_isr(static_cast<uint16_t>(2500 + 62'500), last_edge + config.stale_ms);
    t.update(last_edge + config.stale_ms);
    CHECK(t.rpm() == 60);
}

TEST_CASE("tachometer: an edge after the stale time starts a new reference instead of a period") {
    Tachometer t(config);
    uint32_t now = 0;
    SECTION("from time 0") {}
    SECTION("across the time wrap") {
        now = max_ms - 570; // the stale time ends before the wrap, the late edge comes after it
    }
    edges(t, 0, period_ticks, 3, now); // the reference sits at 2500
    t.update(now);
    REQUIRE(t.rpm() == period_rpm);

    // 600 ms later the counter has wrapped once: a 16-bit difference would read 75000 - 65536 = 9464 ticks, a
    // believable period of a slow fan
    now += 600;
    t.on_capture_isr(static_cast<uint16_t>(2500 + 75000), now);
    t.on_capture_isr(static_cast<uint16_t>(2500 + 75000 + period_ticks), now += 10);
    t.update(now);
    CHECK(t.rpm() == period_rpm);
    CHECK(t.rejects() == 0);
}

TEST_CASE("tachometer: a stop longer than the time wrap still starts a new reference") {
    Tachometer t(config);
    uint32_t now = 0;
    edges(t, 0, period_ticks, 3, now); // the reference sits at 2500
    const uint32_t last_edge = now - 10;
    t.update(now);
    REQUIRE(t.rpm() == period_rpm);
    t.update(last_edge + config.stale_ms + 1);
    REQUIRE(t.rpm() == 0);

    // 2^32 ms + 10 ms later the time difference reads 10 ms
    t.on_capture_isr(2500 + period_ticks, last_edge + 10);
    t.update(last_edge + 10);
    CHECK(t.rpm() == 0);
}
