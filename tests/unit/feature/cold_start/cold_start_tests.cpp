#include <feature/cold_start/cold_start_logic.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace buddy::cold_start;

namespace {

/// Core One: nozzle and heatbreak thermistor, no head electronics
Inputs coreone(float chamber, float bed, float nozzle, float heatbreak, uint32_t now_s = 0) {
    Inputs in;
    in.now_s = now_s;
    in.chamber = chamber;
    in.bed = bed;
    in.nozzle = nozzle;
    in.heatbreak = heatbreak;
    return in;
}

/// Core One INDX: no heatbreak sensor, nozzle reading only with a tool picked, head electronics with their own limit
Inputs indx(float chamber, float bed, std::optional<float> nozzle, std::optional<float> head, uint32_t now_s = 0) {
    Inputs in;
    in.now_s = now_s;
    in.chamber = chamber;
    in.bed = bed;
    in.nozzle = nozzle;
    in.head = head;
    in.head_expected = true;
    return in;
}

Inputs heating(Inputs in, bool bed = true, bool nozzle = false) {
    in.bed_heating = bed;
    in.nozzle_heating = nozzle;
    return in;
}

/// Nozzle heating was requested and is held back
Inputs requested(Inputs in) {
    in.nozzle_requested = true;
    return in;
}

/// Feeds the same idle inputs for long enough to count as agreement (t = 0 .. 10 s)
Outputs settle(Logic &l, Inputs in) {
    in.now_s = 0;
    l.step(in);
    in.now_s = 10;
    return l.step(in);
}

} // namespace

TEST_CASE("Normal room: behaviour is unchanged") {
    Logic l;
    auto out = settle(l, coreone(22, 21, 23, 22));
    CHECK_FALSE(out.chamber_fault);
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);

    // Chamber thermistor goes bad during a print -> fatal error
    out = l.step(heating(coreone(-3, 60, 215, 40, 600), true, true));
    CHECK(out.chamber_fault);
    CHECK_FALSE(out.mintemp_relaxed);
}

TEST_CASE("Rooms that are within the limits today are not touched") {
    Logic l;
    auto out = settle(l, coreone(7, 7, 7, 7));
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);

    Logic l2;
    out = settle(l2, coreone(5, 5, 5, 5));
    CHECK_FALSE(out.mintemp_relaxed);

    Logic l3;
    out = settle(l3, indx(12, 12, std::nullopt, 12));
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);
}

TEST_CASE("Disconnected chamber thermistor is always fatal") {
    Logic l;
    CHECK(l.step(coreone(-60, 21, 23, 22)).chamber_fault);
    // ... even in a cold room, idle
    Logic l2;
    CHECK_FALSE(settle(l2, coreone(-4, -5, -6, 0)).chamber_fault);
    CHECK(l2.step(coreone(-60, -5, -6, 0, 20)).chamber_fault);
}

TEST_CASE("Agreement has to last") {
    Logic l;
    // A single agreeing sample is not enough (e.g. bed value before its first ADC reading)
    CHECK_FALSE(l.step(coreone(-5, -1, -5, 0, 0)).mintemp_relaxed);
    CHECK_FALSE(l.step(coreone(-5, -1, -5, 0, 9)).mintemp_relaxed);
    // Interrupted
    CHECK_FALSE(l.step(coreone(-5, 20, -5, 0, 10)).mintemp_relaxed);
    CHECK_FALSE(l.step(coreone(-5, -4, -5, 0, 11)).mintemp_relaxed);
    CHECK_FALSE(l.step(coreone(-5, -4, -5, 0, 20)).mintemp_relaxed);
    CHECK(l.step(coreone(-5, -4, -5, 0, 21)).mintemp_relaxed);

    // Without it, a cold chamber reading is a fault once something heats
    Logic l2;
    l2.step(coreone(-5, -1, -5, 0, 0));
    CHECK(l2.step(heating(coreone(-5, 60, 215, 40, 600), true, true)).chamber_fault);
}

TEST_CASE("Power-on in a freezing workshop") {
    Logic l;
    auto out = settle(l, coreone(-4, -5, -9, 0));
    CHECK_FALSE(out.chamber_fault);
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);

    // Bed warm-up, chamber still below zero
    out = l.step(requested(heating(coreone(-2, 20, -5, 1, 60))));
    CHECK_FALSE(out.chamber_fault);
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);

    // Hotend warmed through, but not yet with headroom
    out = l.step(requested(heating(coreone(12, 60, 7, 8, 600))));
    CHECK(out.nozzle_locked);

    out = l.step(requested(heating(coreone(18, 60, 11, 12, 900))));
    CHECK_FALSE(out.nozzle_locked);

    // Nozzle heating: no re-lock even if the heatbreak fan pulls the heatbreak down a bit
    out = l.step(heating(coreone(18, 60, 150, 4, 910), true, true));
    CHECK_FALSE(out.nozzle_locked);
}

TEST_CASE("0-5 degC room: bed below BED_MINTEMP, chamber above zero") {
    Logic l;
    auto out = settle(l, coreone(4, 3, 3, 4));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);
    CHECK_FALSE(out.chamber_fault);
}

TEST_CASE("Cold reading without cross-validation is a fault once heating") {
    Logic l;
    // Chamber says -10, bed says 20: not validated
    auto out = settle(l, coreone(-10, 20, 20, 20));
    CHECK_FALSE(out.chamber_fault); // nothing heats, nothing to protect
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);

    out = l.step(heating(coreone(-10, 20, 20, 20, 20)));
    CHECK(out.chamber_fault);
}

TEST_CASE("Chamber reading sinking during warm-up is a fault") {
    Logic l;
    settle(l, coreone(-4, -5, -6, 0));
    CHECK_FALSE(l.step(heating(coreone(-9, 30, -3, 2, 60))).chamber_fault);
    CHECK(l.step(heating(coreone(-16, 40, 0, 4, 120))).chamber_fault);
}

TEST_CASE("Second print in a cold room: warm bed, cold air") {
    Logic l;
    settle(l, coreone(-4, -5, -6, 0));
    l.step(heating(coreone(30, 60, 215, 40, 3600), true, true));

    // Print done, door opened, air is below zero again while the bed is still warm
    auto out = l.step(coreone(-2, 25, 12, 11, 4000));
    CHECK_FALSE(out.chamber_fault);
    out = l.step(heating(coreone(-2, 25, 12, 11, 4010)));
    CHECK_FALSE(out.chamber_fault);
    CHECK(out.mintemp_relaxed);
}

TEST_CASE("Room warms up: back to the strict limits") {
    Logic l;
    CHECK(settle(l, coreone(-4, -5, -6, 0)).mintemp_relaxed);
    l.step(coreone(15, 14, 15, 15, 7200));
    auto out = l.step(coreone(15, 14, 15, 15, 7210));
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);
    CHECK(l.step(heating(coreone(-1, 60, 215, 40, 9000), true, true)).chamber_fault);
}

TEST_CASE("A requested heating is not held back forever") {
    Logic l;
    settle(l, coreone(-15, -15, -15, 0));

    // Nobody asks for nozzle heat: the lock just stays, harmlessly
    Outputs out;
    for (uint32_t t = 60; t <= 6 * 3600; t += 60) {
        out = l.step(heating(coreone(8, 60, 4, 4, t)));
    }
    CHECK(out.nozzle_locked);

    // Requested at t0: released 30 minutes later even though the hotend never got warm enough.
    // The regular MINTEMP check then reports it.
    const uint32_t t0 = 7 * 3600;
    CHECK(l.step(requested(heating(coreone(8, 60, 4, 4, t0)))).nozzle_locked);
    CHECK(l.step(requested(heating(coreone(8, 60, 4, 4, t0 + 30 * 60 - 1)))).nozzle_locked);
    CHECK_FALSE(l.step(requested(heating(coreone(8, 60, 4, 4, t0 + 30 * 60)))).nozzle_locked);
    // Stays released even if the hotend has not picked the release up yet
    CHECK_FALSE(l.step(requested(heating(coreone(8, 60, 4, 4, t0 + 30 * 60 + 1)))).nozzle_locked);
    // Heater is free now (nozzle_heating) -> no re-lock
    CHECK_FALSE(l.step(heating(coreone(8, 60, 4, 4, t0 + 30 * 60 + 2), true, true)).nozzle_locked);

    // Target switched off: the lock is back, and a new request gets the full time again
    CHECK(l.step(heating(coreone(8, 60, 4, 4, t0 + 3600))).nozzle_locked);
    CHECK(l.step(requested(heating(coreone(8, 60, 4, 4, t0 + 3601)))).nozzle_locked);
    CHECK(l.step(requested(heating(coreone(8, 60, 4, 4, t0 + 3601 + 30 * 60 - 1)))).nozzle_locked);
    CHECK_FALSE(l.step(requested(heating(coreone(8, 60, 4, 4, t0 + 3601 + 30 * 60)))).nozzle_locked);
}

TEST_CASE("No data from the extension board") {
    Logic l;
    Inputs in;
    in.bed = -5;
    in.nozzle = -5;
    in.heatbreak = 0;
    l.step(in);
    in.now_s = 60;
    auto out = l.step(in);
    CHECK_FALSE(out.chamber_fault);
    CHECK_FALSE(out.mintemp_relaxed); // cannot validate -> strict limits
    CHECK_FALSE(out.nozzle_locked);
}

TEST_CASE("Core One L: no bed reading from the AC controller, no verification") {
    Logic l;
    // The mainboard substitutes 0 degC for a missing reading; it would agree with a cold chamber
    Inputs in = coreone(-3, 0, -3, 0);
    in.bed_valid = false;
    auto out = settle(l, in);
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);
    in.now_s = 600;
    in.bed_heating = true;
    CHECK(l.step(in).chamber_fault);

    // Once the reading is there, the room is verified as usual
    Logic l2;
    out = settle(l2, coreone(-3, -2, -3, 0));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);
}

TEST_CASE("Core One L: the agreement time starts over when the bed reading comes back") {
    Logic l;
    Inputs in = coreone(-3, -2, -3, 0);
    l.step(in);

    // A gap in the controller data in the middle of the 10 s ...
    in.now_s = 6;
    in.bed_valid = false;
    l.step(in);
    in.bed_valid = true;
    in.now_s = 7;
    l.step(in);

    // ... means 10 s from its end, not from the start
    in.now_s = 12;
    CHECK_FALSE(l.step(in).mintemp_relaxed);
    in.now_s = 16;
    CHECK_FALSE(l.step(in).mintemp_relaxed);
    in.now_s = 17;
    CHECK(l.step(in).mintemp_relaxed);

    // Losing the reading later does not revoke the verification
    in.now_s = 30;
    in.bed_valid = false;
    in.bed_heating = true;
    const auto out = l.step(in);
    CHECK(out.mintemp_relaxed);
    CHECK_FALSE(out.chamber_fault);
}

TEST_CASE("Core One L: a bed value the extension board sends for NaN does not verify the room") {
    Logic l;
    // -100 degC is what the extension board sends when the controller reports NaN
    auto out = settle(l, coreone(-3, -100, -3, 0));
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);
    CHECK(l.step(heating(coreone(-3, -100, -3, 0, 600))).chamber_fault);
}

TEST_CASE("INDX: power-on in a freezing workshop, no tool picked") {
    Logic l;
    auto out = settle(l, indx(-4, -5, std::nullopt, -4));
    CHECK_FALSE(out.chamber_fault);
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);

    // Head is past its own limit, but without headroom
    out = l.step(heating(indx(14, 60, std::nullopt, 12, 600)));
    CHECK(out.nozzle_locked);

    out = l.step(heating(indx(20, 60, std::nullopt, 16, 900)));
    CHECK_FALSE(out.nozzle_locked);
}

TEST_CASE("INDX: a cold tool picked after the lock was released locks again") {
    Logic l;
    settle(l, indx(-4, -5, std::nullopt, -4));
    CHECK_FALSE(l.step(heating(indx(20, 60, std::nullopt, 16, 900))).nozzle_locked);

    // A tool coming from the dock starts held back, so it does not count as heating
    auto out = l.step(requested(heating(indx(20, 60, 3, 16, 910))));
    CHECK(out.nozzle_locked);
    out = l.step(requested(heating(indx(22, 60, 11, 18, 1000))));
    CHECK_FALSE(out.nozzle_locked);

    // A tool between the limit and the headroom does not lock
    CHECK_FALSE(l.step(requested(heating(indx(22, 60, 7, 18, 1100)))).nozzle_locked);
}

TEST_CASE("INDX: 5-10 degC room is too cold for the head only") {
    // Bed and chamber are within their limits, the head electronics are not
    Logic l;
    auto out = settle(l, indx(9, 9, std::nullopt, 9));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);

    // Without an INDX head the same room needs nothing
    Logic l2;
    out = settle(l2, coreone(9, 9, 9, 9));
    CHECK_FALSE(out.mintemp_relaxed);
    CHECK_FALSE(out.nozzle_locked);
}

TEST_CASE("INDX: head data dropping out does not change the state") {
    Logic l;
    auto out = settle(l, indx(9, 9, std::nullopt, 9));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);

    out = l.step(indx(9, 9, std::nullopt, std::nullopt, 11));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);

    out = l.step(indx(9, 9, std::nullopt, 9, 12));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);
}

TEST_CASE("INDX: head that has not reported yet counts as cold in a cold room") {
    Logic l;
    auto out = settle(l, indx(-4, -5, std::nullopt, std::nullopt));
    CHECK(out.mintemp_relaxed);
    CHECK(out.nozzle_locked);
    CHECK_FALSE(l.step(heating(indx(20, 60, std::nullopt, 16, 900))).nozzle_locked);
}

TEST_CASE("INDX: after a hold ran out of time, a later cold tool is held again") {
    Logic l;
    settle(l, indx(-4, -5, std::nullopt, -4));
    CHECK(l.step(requested(heating(indx(8, 60, 3, 12, 100)))).nozzle_locked);
    CHECK_FALSE(l.step(requested(heating(indx(8, 60, 6, 12, 100 + 30 * 60)))).nozzle_locked);
    // Printing, everything warm
    CHECK_FALSE(l.step(heating(indx(25, 60, 215, 30, 4000), true, true)).nozzle_locked);
    // Next tool comes out of the dock cold
    CHECK(l.step(requested(heating(indx(25, 60, 3, 30, 5000)))).nozzle_locked);
}

TEST_CASE("INDX: normal room, no lock") {
    Logic l;
    CHECK_FALSE(settle(l, indx(22, 21, std::nullopt, 22)).nozzle_locked);
    Logic l2;
    CHECK_FALSE(settle(l2, indx(22, 21, std::nullopt, std::nullopt)).nozzle_locked);
}
