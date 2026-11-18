/// @file
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <feature/chamber/htc_retry_latch.hpp>

namespace {

constexpr uint32_t step_ms = 100;
constexpr HtcRetryLatch::Config config {
    .max_failed = 3,
    .worked_ms = 60'000,
};

// Runs steps of the same input for the duration
void run(HtcRetryLatch &l, bool retrying, bool target_sent, uint32_t &now_ms, uint32_t duration_ms) {
    const uint32_t end = now_ms + duration_ms;
    while (now_ms < end) {
        l.update(retrying, target_sent, now_ms);
        now_ms += step_ms;
    }
}

// One failing retry cycle: the bits held for 30 s, then clear for 2 s while the heater tries again
void fail_once(HtcRetryLatch &l, uint32_t &now_ms) {
    run(l, true, true, now_ms, 30'000);
    run(l, false, true, now_ms, 2'000);
}

} // namespace

TEST_CASE("htc retry latch: a single retry fault does not exhaust it") {
    HtcRetryLatch l(config);
    uint32_t now = 0;
    fail_once(l, now);
    CHECK(l.failed() == 1);
    CHECK_FALSE(l.exhausted());
}

TEST_CASE("htc retry latch: the third failed retry exhausts it, and it stays so") {
    HtcRetryLatch l(config);
    uint32_t now = 0;
    fail_once(l, now);
    fail_once(l, now);
    CHECK_FALSE(l.exhausted());
    fail_once(l, now);
    CHECK(l.exhausted());
    for (int i = 0; i < 10; ++i) {
        fail_once(l, now);
    }
    CHECK(l.exhausted());
    CHECK(l.failed() == config.max_failed);
}

TEST_CASE("htc retry latch: a retry that works clears it") {
    HtcRetryLatch l(config);
    uint32_t now = 0;
    for (int i = 0; i < 3; ++i) {
        fail_once(l, now);
    }
    REQUIRE(l.exhausted());
    // Already 2 s clear from the last cycle: one step short of worked_ms keeps it
    run(l, false, true, now, config.worked_ms - 2'000 - step_ms);
    CHECK(l.exhausted());
    run(l, false, true, now, 2 * step_ms);
    CHECK_FALSE(l.exhausted());
    CHECK(l.failed() == 0);
}

TEST_CASE("htc retry latch: clear bits without a target prove nothing") {
    HtcRetryLatch l(config);
    uint32_t now = 0;
    for (int i = 0; i < 3; ++i) {
        fail_once(l, now);
    }
    run(l, false, false, now, 10 * config.worked_ms);
    CHECK(l.exhausted());
    // The time counts only from when a target is sent again
    run(l, false, true, now, config.worked_ms - step_ms);
    CHECK(l.exhausted());
    run(l, false, true, now, 2 * step_ms);
    CHECK_FALSE(l.exhausted());
}

TEST_CASE("htc retry latch: a target change starts the count again") {
    HtcRetryLatch l(config);
    uint32_t now = 0;
    for (int i = 0; i < 3; ++i) {
        fail_once(l, now);
    }
    REQUIRE(l.exhausted());
    run(l, true, true, now, 1'000);
    l.target_changed();
    CHECK_FALSE(l.exhausted());
    CHECK(l.failed() == 0);
    // The bits still held from before the change are not a new edge
    run(l, true, true, now, 10'000);
    CHECK(l.failed() == 0);
}

TEST_CASE("htc retry latch: a bit held over the target change counts once it rises again") {
    HtcRetryLatch l(config);
    uint32_t now = 0;
    run(l, true, true, now, 10'000);
    l.target_changed();
    run(l, true, true, now, 20'000);
    run(l, false, true, now, 2'000);
    run(l, true, true, now, 1'000);
    CHECK(l.failed() == 1);
}

TEST_CASE("htc retry latch: a returned controller starts the count again, however long it was away") {
    const uint32_t away_ms = GENERATE(3'000, config.worked_ms / 2, 2 * config.worked_ms);
    HtcRetryLatch l(config);
    uint32_t now = 0;
    for (int i = 0; i < 3; ++i) {
        fail_once(l, now);
    }
    REQUIRE(l.exhausted());
    now += away_ms;
    l.controller_returned();
    CHECK(l.failed() == 0);
    fail_once(l, now);
    fail_once(l, now);
    CHECK_FALSE(l.exhausted());
    fail_once(l, now);
    CHECK(l.exhausted());
}
