#include <catch2/catch_test_macros.hpp>

#include <control/heater_limiter.hpp>

#include <cstring>

namespace {

constexpr uint32_t budget_mw = 320'000;
constexpr uint32_t worst_case_mw = (24'000u * 24'000u) / 620u; // 24 V into the element's 0.62 ohm minimum
constexpr uint16_t slew = 20;
constexpr HeaterLimiter::Config config {
    .budget_mw = budget_mw,
    .worst_case_mw = worst_case_mw,
    .slew = slew,
    .gain_num = 1,
    .gain_den = 1,
    .hard_cut_pct = 90,
    .load_present_mw = 5000,
};
constexpr uint16_t soft_start = (budget_mw * 1000u) / worst_case_mw; // 344

} // namespace

TEST_CASE("heater limiter: the soft start lands on the budget at the worst-case resistance") {
    HeaterLimiter l(config);
    CHECK(l.soft_start() == soft_start);
    CHECK(l.limit() == soft_start);
}

TEST_CASE("heater limiter: the deadbeat solve opens at the slew") {
    HeaterLimiter l(config);
    // Half the budget at the soft start: the solve asks for twice the duty, the slew allows one step
    l.update(1000, soft_start, budget_mw / 2, true, false);
    CHECK(l.limit() == soft_start + slew);
}

TEST_CASE("heater limiter: a deep cut is taken in full") {
    HeaterLimiter l(config);
    l.update(1000, soft_start, 2 * budget_mw, true, false);
    CHECK(l.limit() == soft_start / 2);
}

TEST_CASE("heater limiter: a shallow cut is damped by the gain") {
    auto half_gain = config;
    half_gain.gain_den = 2;
    HeaterLimiter l(half_gain);
    const int32_t measured = 340'000; // 6 % over budget, inside the 10 % hard-cut band
    l.update(1000, soft_start, measured, true, false);
    const uint16_t target = static_cast<uint16_t>((static_cast<uint32_t>(soft_start) * budget_mw) / measured);
    CHECK(l.limit() == soft_start - (soft_start - target) / 2); // 344 -> 334, half the step to 323
}

TEST_CASE("heater limiter: a load that draws nothing re-arms the soft start") {
    HeaterLimiter l(config);
    l.update(1000, soft_start, budget_mw / 2, true, false);
    REQUIRE(l.limit() > soft_start);
    l.update(1000, l.limit(), 1000, true, false);
    CHECK(l.limit() == soft_start);
}

TEST_CASE("heater limiter: without a measurement or a duty the ceiling holds") {
    HeaterLimiter l(config);
    l.update(1000, soft_start, budget_mw / 2, true, false);
    const uint16_t held = l.limit();
    l.update(1000, held, budget_mw / 2, false, false);
    CHECK(l.limit() == held);
    l.update(1000, 0, budget_mw / 2, true, false);
    CHECK(l.limit() == held);
}

TEST_CASE("heater limiter: no request or a fault re-arms the soft start") {
    HeaterLimiter l(config);
    l.update(1000, soft_start, budget_mw / 2, true, false);
    REQUIRE(l.limit() > soft_start);
    l.update(0, l.limit(), budget_mw / 2, true, false);
    CHECK(l.limit() == soft_start);

    l.update(1000, soft_start, budget_mw / 2, true, false);
    REQUIRE(l.limit() > soft_start);
    l.update(1000, l.limit(), budget_mw / 2, true, true);
    CHECK(l.limit() == soft_start);
}

namespace {

// Flips one bit of the ceiling's primary copy, found in the object as the value followed by its inverse
void corrupt_limit(HeaterLimiter &l, uint16_t limit) {
    unsigned char bytes[sizeof(l)];
    std::memcpy(bytes, &l, sizeof(l));
    for (size_t offset = 0; offset + 4 <= sizeof(bytes); offset += 2) {
        uint16_t value, inverse;
        std::memcpy(&value, bytes + offset, 2);
        std::memcpy(&inverse, bytes + offset + 2, 2);
        if (value == limit && inverse == static_cast<uint16_t>(~limit)) {
            bytes[offset + 1] ^= 0x02; // bit 9: +512 per-mille, a ceiling past full duty
            std::memcpy(&l, bytes, sizeof(l));
            return;
        }
    }
    FAIL("ceiling store not found in the object");
}

} // namespace

TEST_CASE("heater limiter: a ceiling whose copies disagree re-arms the soft start") {
    HeaterLimiter l(config);
    l.update(1000, soft_start, budget_mw / 2, true, false);
    const uint16_t raised = l.limit();
    REQUIRE(raised > soft_start);
    REQUIRE(l.rearms() == 0);

    corrupt_limit(l, raised);
    CHECK(l.limit() == soft_start); // the read itself repairs, before any duty is derived from it
    CHECK(l.rearms() == 1);

    corrupt_limit(l, soft_start);
    l.update(1000, soft_start, budget_mw / 2, true, false); // and so does the update
    CHECK(l.rearms() == 2);
    CHECK(l.limit() == soft_start + slew); // solved on from the soft start, not from the corrupted value
}
