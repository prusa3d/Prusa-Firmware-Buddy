#include <catch2/catch_test_macros.hpp>

#include <control/dead_man.hpp>

namespace {

constexpr uint8_t limit = 100; // 5 s of 50 ms windows

} // namespace

TEST_CASE("dead man: trips after the limit of silent windows") {
    DeadMan d;
    CHECK_FALSE(d.tripped(limit)); // nothing seen yet: the caller treats a missing command on its own
    d.window(7);
    for (int i = 0; i < limit - 1; ++i) {
        d.window(7);
        CHECK_FALSE(d.tripped(limit));
    }
    d.window(7);
    CHECK(d.tripped(limit));
}

TEST_CASE("dead man: a changed activity restarts the count") {
    DeadMan d;
    d.window(7);
    for (int i = 0; i < limit; ++i) {
        d.window(7);
    }
    REQUIRE(d.tripped(limit));
    d.window(8);
    CHECK_FALSE(d.tripped(limit));
    CHECK(d.silent_windows() == 0);
}

TEST_CASE("dead man: the count saturates, so a corrupted count is late by a bounded number of windows") {
    DeadMan d;
    d.window(7);
    for (int i = 0; i < 1000; ++i) {
        d.window(7);
    }
    CHECK(d.silent_windows() == UINT8_MAX);
    CHECK(d.tripped(limit));
    // Whatever value a flipped bit leaves in the 8-bit count, the trip is at most 255 windows away
    d.window(8);
    for (int i = 0; i <= UINT8_MAX; ++i) {
        d.window(8);
    }
    CHECK(d.tripped(limit));
}
