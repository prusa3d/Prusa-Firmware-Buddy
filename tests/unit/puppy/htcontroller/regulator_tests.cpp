#include <catch2/catch_test_macros.hpp>

#include <control/regulator.hpp>

namespace {

constexpr uint32_t period_ms = 5000;
constexpr uint32_t ti_ms = 60'000;
constexpr int32_t pi_setpoint = 66'000;
constexpr int32_t band_setpoint = 60'000;
constexpr Regulator::Config pi_config { pi_setpoint, 6000, period_ms, ti_ms };
constexpr Regulator::Config band_config { band_setpoint, 7000, period_ms, 0 };

// One period of samples at a constant temperature, then the tick that closes it
bool tick(Regulator &r, uint32_t &now_ms, int32_t milli_c, int32_t setpoint_milli_c = pi_setpoint) {
    r.sample(milli_c);
    now_ms += period_ms;
    return r.update(now_ms, setpoint_milli_c);
}

} // namespace

TEST_CASE("regulator: the proportional band") {
    Regulator r(band_config);
    uint32_t now = 0;
    r.start(now);
    REQUIRE(r.output() == 0);

    CHECK(tick(r, now, 50'000, band_setpoint));
    CHECK(r.output() == 1000);
    tick(r, now, 60'000, band_setpoint);
    CHECK(r.output() == 1000);
    tick(r, now, 63'500, band_setpoint);
    CHECK(r.output() == 500);
    tick(r, now, 67'000, band_setpoint);
    CHECK(r.output() == 0);
    tick(r, now, 80'000, band_setpoint);
    CHECK(r.output() == 0);
}

TEST_CASE("regulator: the setpoint is clamped to its maximum") {
    Regulator r(band_config);
    uint32_t now = 0;
    r.start(now);
    tick(r, now, 63'500, 90'000); // asked for 90 C, held at the 60 C maximum
    CHECK(r.output() == 500);
}

TEST_CASE("regulator: a deadline beyond one period is pulled back") {
    Regulator r(band_config);
    r.start(1'000'000); // as if the deadline word had been corrupted far into the future
    CHECK_FALSE(r.update(0, band_setpoint)); // pulled back to one period from now, not due yet
    CHECK_FALSE(r.update(period_ms - 1, band_setpoint));
    CHECK(r.update(period_ms, band_setpoint));
}

TEST_CASE("regulator: a deadline more than one period in the past is pulled forward") {
    Regulator r(band_config);
    r.start(0); // as if the deadline word had been corrupted far into the past
    const uint32_t now = 1'000'000;
    CHECK_FALSE(r.update(now, band_setpoint)); // one period from now, not a tick at every window until then
    CHECK_FALSE(r.update(now + period_ms - 1, band_setpoint));
    CHECK(r.update(now + period_ms, band_setpoint));
    CHECK_FALSE(r.update(now + period_ms + 1, band_setpoint)); // the schedule continues from there
}

TEST_CASE("regulator: a period without a sample is zero power") {
    Regulator r(band_config);
    uint32_t now = 0;
    r.start(now);
    now += period_ms;
    CHECK(r.update(now, band_setpoint));
    CHECK_FALSE(r.average_valid());
    CHECK(r.output() == 0);
}

TEST_CASE("regulator: the integral works the band's bias off, downward only") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);

    // 1 K above the setpoint, inside the band: the output falls below the proportional 833 tick by tick
    tick(r, now, 67'000);
    const uint16_t first = r.output();
    CHECK(first < 833);
    tick(r, now, 67'000);
    CHECK(r.output() < first);
    CHECK(r.integral_ppm() < 0);

    // Below the setpoint the proportional part saturates, so the integral stays where it is
    const int32_t before = r.integral_ppm();
    tick(r, now, 40'000);
    CHECK(r.output() == 1000);
    CHECK(r.integral_ppm() == before);
}

TEST_CASE("regulator: the integral never adds power above the band") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);
    for (int i = 0; i < 200; ++i) {
        tick(r, now, 65'500); // just under the setpoint, inside (0, 1000) once the integral has pulled the output down
    }
    CHECK(r.integral_ppm() <= 0);
    CHECK(r.integral_ppm() >= Regulator::integral_min);
    CHECK(r.output() <= 1000);
}

TEST_CASE("regulator: track puts the output at the delivered power") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);

    // Under the setpoint the proportional part is over 1000; tracking 650 takes the difference off
    tick(r, now, 64'000); // 1333 proportional
    r.track(650);
    CHECK(r.output() == 650);
    CHECK(r.integral_ppm() == 650'000 - 1'333'333);

    // Far under it, the integral bottoms out and the output stays above the tracked value
    tick(r, now, 40'000); // 5333 proportional
    r.track(650);
    CHECK(r.integral_ppm() == Regulator::integral_min);
    CHECK(r.output() == 1000);

    // Over the setpoint with less proportional than tracked: the integral can only subtract, so it is zero
    tick(r, now, 67'000); // 833 proportional
    r.track(900);
    CHECK(r.integral_ppm() == 0);
    CHECK(r.output() == 833);
}

TEST_CASE("regulator: tracking a saturated output to itself winds the integral down") {
    // Why the caller must not track on a tie: far under the setpoint the output saturates and update() keeps the
    // integral at zero, but tracking the same full power takes the whole proportional excess off the integral.
    Regulator r(Regulator::Config { 60'000, 7000, period_ms, ti_ms });
    uint32_t now = 0;
    r.start(now);
    tick(r, now, 40'000, 60'000);
    REQUIRE(r.output() == 1000);
    CHECK(r.integral_ppm() == 0);
    r.track(1000);
    CHECK(r.output() == 1000);
    CHECK(r.integral_ppm() == Regulator::integral_min);
}

TEST_CASE("regulator: after tracking the next tick integrates from the tracked value") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);
    tick(r, now, 65'000); // 1167 proportional, output saturated
    r.track(700);
    REQUIRE(r.output() == 700);
    const int32_t tracked = r.integral_ppm();

    // Passes the setpoint: the proportional part falls under 1000 and the output falls with it, from 700 not 1000
    tick(r, now, 66'500); // 917 proportional
    CHECK(r.output() < 700 - 200);
    CHECK(r.output() > 700 - 300);
    CHECK(r.integral_ppm() < tracked); // and the integral keeps working the error off
}

TEST_CASE("regulator: track does nothing without a valid average or in the pure band") {
    Regulator pi(pi_config);
    uint32_t now = 0;
    pi.start(now);
    pi.track(500);
    CHECK(pi.output() == 0);
    CHECK(pi.integral_ppm() == 0);

    Regulator band(band_config);
    band.start(now);
    tick(band, now, 50'000, band_setpoint);
    band.track(500);
    CHECK(band.output() == 1000);
}

TEST_CASE("regulator: a tracking limiter takes over as its temperature passes the setpoint") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);
    // Under the setpoint it tracks a demand of 540 tick after tick: equal, never below (from 63 C on, where the
    // proportional part is within the integral's reach of the demand)
    for (int32_t milli_c = 63'000; milli_c < 66'000; milli_c += 1000) {
        tick(r, now, milli_c);
        r.track(540);
        CHECK(r.output() == 540);
    }
    // Over it, one tick puts it under the demand: the proportional part has fallen 250 from the tracked point
    // (167 per kelvin of this 6 K band) and the integral has started working down
    tick(r, now, 66'500); // 917 proportional
    CHECK(r.output() < 290);
    CHECK(r.output() > 275);
}

TEST_CASE("regulator: preloaded to the minimum it restarts from nothing") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);
    r.preload_integral_min();
    CHECK(r.integral_ppm() == Regulator::integral_min);

    // Above the setpoint the proportional part is under 1000, so the sum is zero and nothing integrates
    tick(r, now, 67'000);
    CHECK(r.output() == 0);
    CHECK(r.integral_ppm() == Regulator::integral_min);

    // Under the setpoint it climbs tick by tick instead of jumping to full power
    tick(r, now, 65'000);
    const uint16_t first = r.output();
    CHECK(first > 0);
    CHECK(first < 200);
    tick(r, now, 65'000);
    CHECK(r.output() > first);
    CHECK(r.output() < 1000);
}

TEST_CASE("regulator: stop and start clear everything") {
    Regulator r(pi_config);
    uint32_t now = 0;
    r.start(now);
    tick(r, now, 67'000);
    REQUIRE(r.integral_ppm() < 0);
    r.stop();
    CHECK_FALSE(r.enabled());
    CHECK(r.output() == 0);
    CHECK(r.integral_ppm() == 0);
    r.start(now);
    CHECK(r.enabled());
    CHECK(r.output() == 0);
    CHECK_FALSE(r.average_valid());
}
