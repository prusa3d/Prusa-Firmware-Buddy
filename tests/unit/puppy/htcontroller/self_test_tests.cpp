/// @file
#include <catch2/catch_test_macros.hpp>

#include <config.hpp>
#include <control/self_test.hpp>

namespace {

constexpr uint32_t window_ms = 50;
constexpr uint32_t rail_settle_ms = 200;
constexpr SelfTest::Config config {
    .duty_permille = 250,
    .settle_windows = 1,
    .measure_windows = 2,
    .step_timeout_windows = 20,
    .off_max_ma = 500,
    .on_min_ma = 800,
    .on_max_ma = 8000,
    .peak_max_ma = 15000,
};

/// What the firmware runs with
constexpr SelfTest::Config shipped_config {
    .duty_permille = htcontroller::config::self_test_duty_permille,
    .settle_windows = htcontroller::config::self_test_settle_windows,
    .measure_windows = htcontroller::config::self_test_measure_windows,
    .step_timeout_windows = htcontroller::config::self_test_step_timeout_windows,
    .off_max_ma = htcontroller::config::self_test_off_max_ma,
    .on_min_ma = htcontroller::config::self_test_on_min_ma,
    .on_max_ma = htcontroller::config::self_test_on_max_ma,
    .peak_max_ma = htcontroller::config::fw_trip_ma,
};
static_assert(window_ms == htcontroller::config::power_window_ms);
static_assert(rail_settle_ms == htcontroller::config::rail_settle_ms);

using Step = SelfTest::Step;

/// The board under test: a current per switch state, an amplifier offset, the rail's settle time
struct Board {
    int32_t offset_ma = 120;
    int32_t rail_only_ma = 0; ///< what flows with the enable up and the duty 0, past the offset
    int32_t heater_on_ma = 3000;
    int32_t heater_on_peak_ma = 9000;
    int32_t rail_off_ma = 0;
    int32_t all_off_ma = 0;
    bool latch = false;
    bool rail_dead = false; ///< the enable never reads back high
};

/// Runs the test on the board, applying each output as the control loop would: the output returned by a window is
/// what the next window measures. Returns the windows it took.
struct Run {
    explicit Run(const SelfTest::Config &test_config = config)
        : test(test_config) {}

    SelfTest test;
    SelfTest::Output applied { false, 0 };
    uint32_t now_ms = 0;
    uint32_t rail_up_ms = 0;
    bool rail_was_up = false;

    SelfTest::Input measure(const Board &b) const {
        int32_t ma = b.offset_ma;
        int32_t peak = b.offset_ma;
        if (applied.enable && applied.duty_permille > 0) {
            ma += b.heater_on_ma;
            peak += b.heater_on_peak_ma;
        } else if (applied.enable) {
            ma += b.rail_only_ma;
            peak = ma;
        } else if (applied.duty_permille > 0) {
            ma += b.rail_off_ma;
            peak = ma;
        } else {
            ma += b.all_off_ma;
            peak = ma;
        }
        const bool settled = !b.rail_dead && applied.enable && now_ms - rail_up_ms >= rail_settle_ms;
        return { .rail_ma = ma, .rail_max_ma = peak, .rail_settled = settled, .hw_latch_active = b.latch };
    }

    void window(const Board &b) {
        now_ms += window_ms;
        const SelfTest::Output out = test.update(measure(b));
        if (out.enable && !rail_was_up) {
            rail_up_ms = now_ms;
        }
        rail_was_up = out.enable;
        applied = out;
    }

    unsigned run(const Board &b, unsigned max_windows = 200) {
        unsigned n = 0;
        while (!test.done() && n < max_windows) {
            window(b);
            ++n;
        }
        return n;
    }
};

} // namespace

TEST_CASE("self test: a healthy board passes with everything off at the end") {
    Run r;
    const unsigned windows = r.run(Board {});
    CHECK(r.test.passed());
    CHECK(r.test.offset_ma() == 120);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
    // One skipped and two judged windows per step. Rail-only judges from its 4th window (the rail settle).
    CHECK(windows == 17);
}

TEST_CASE("self test: the outputs follow the steps") {
    Run r;
    const Board b {};
    r.window(b); // zero, settling
    CHECK(r.test.step() == Step::zero);
    CHECK_FALSE(r.applied.enable);
    r.window(b);
    r.window(b);
    CHECK(r.test.step() == Step::rail_only);
    CHECK(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
    while (r.test.step() == Step::rail_only) {
        r.window(b);
    }
    CHECK(r.test.step() == Step::heater_on);
    CHECK(r.applied.enable);
    CHECK(r.applied.duty_permille == 250);
    while (r.test.step() == Step::heater_on) {
        r.window(b);
    }
    CHECK(r.test.step() == Step::rail_off);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 250);
    while (r.test.step() == Step::rail_off) {
        r.window(b);
    }
    CHECK(r.test.step() == Step::all_off);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}

TEST_CASE("self test: the heater switch conducting on its own fails the rail-only step") {
    Run r;
    Board b;
    b.rail_only_ma = 6000;
    r.run(b);
    CHECK_FALSE(r.test.passed());
    CHECK(r.test.failed_step() == Step::rail_only);
    CHECK(r.test.failed_ma() == 6000);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}

TEST_CASE("self test: the rail switch conducting on its own fails the rail-off step") {
    Run r;
    Board b;
    b.rail_off_ma = 3000;
    r.run(b);
    CHECK(r.test.failed_step() == Step::rail_off);
    CHECK(r.test.failed_ma() == 3000);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}

TEST_CASE("self test: an offset beyond the no-current limit fails the zero step") {
    Run r;
    Board b;
    b.offset_ma = 600;
    r.run(b);
    CHECK(r.test.failed_step() == Step::zero);
    CHECK(r.test.failed_ma() == 600);
}

TEST_CASE("self test: current appearing with everything off after the switches were driven fails the last step") {
    Run r;
    Board b;
    while (r.test.step() != Step::all_off) {
        r.window(b);
    }
    b.all_off_ma = 600;
    r.run(b);
    CHECK(r.test.failed_step() == Step::all_off);
    CHECK(r.test.failed_ma() == 600);
}

TEST_CASE("self test: the range step fails below and above the range, and on a peak") {
    Run r;
    Board b;
    SECTION("no load") {
        b.heater_on_ma = 0;
        b.heater_on_peak_ma = 0;
        r.run(b);
        CHECK(r.test.failed_ma() == 0);
    }
    SECTION("too much") {
        b.heater_on_ma = 9000;
        r.run(b);
        CHECK(r.test.failed_ma() == 9000);
    }
    SECTION("a peak over the trip") {
        b.heater_on_peak_ma = 16000;
        r.run(b);
        CHECK(r.test.failed_ma() == 16000);
    }
    CHECK(r.test.failed_step() == Step::heater_on);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}

TEST_CASE("self test: the offset is subtracted, not judged") {
    Run r;
    Board b;
    b.offset_ma = 490; // under off_max_ma alone, over it with the smallest leak
    b.rail_only_ma = 400;
    r.run(b);
    CHECK(r.test.passed());
    CHECK(r.test.offset_ma() == 490);
}

TEST_CASE("self test: the hardware latch asserted fails whatever the step") {
    Run r;
    Board b;
    SECTION("from the start") {
        b.latch = true;
        r.run(b);
        CHECK(r.test.failed_step() == Step::zero);
    }
    SECTION("tripped by the test pulse") {
        while (r.test.step() != Step::heater_on) {
            r.window(b);
        }
        b.latch = true;
        r.run(b);
        CHECK(r.test.failed_step() == Step::heater_on);
    }
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}

TEST_CASE("self test: the shipped thresholds pass the measured board and fail a broken one") {
    Run r { shipped_config };
    // MEASURED on beta1 with a cold element (config.hpp)
    Board b { .offset_ma = 73, .heater_on_ma = 2200, .heater_on_peak_ma = 2200 };
    SECTION("healthy") {
        r.run(b);
        CHECK(r.test.passed());
        CHECK(r.test.offset_ma() == 73);
    }
    SECTION("healthy, restarted hot") {
        // MEASURED: ribs at 79 C after a reset while heating
        b.offset_ma = 132;
        b.heater_on_ma = 3711;
        b.heater_on_peak_ma = 3746;
        r.run(b);
        CHECK(r.test.passed());
        CHECK(r.test.offset_ma() == 132);
    }
    SECTION("healthy, the element at its minimum resistance") {
        b.heater_on_ma = htcontroller::config::rail_mv * shipped_config.duty_permille / htcontroller::config::heater_r_min_mohm;
        b.heater_on_peak_ma = b.heater_on_ma;
        r.run(b);
        CHECK(r.test.passed());
    }
    SECTION("no element") {
        b.heater_on_ma = 25;
        b.heater_on_peak_ma = 25;
        r.run(b);
        CHECK(r.test.failed_step() == Step::heater_on);
    }
    SECTION("the heater switch stuck closed") {
        b.rail_only_ma = 2200 * 1000 / shipped_config.duty_permille;
        r.run(b);
        CHECK(r.test.failed_step() == Step::rail_only);
    }
    SECTION("the rail switch stuck closed") {
        b.rail_off_ma = 2200;
        r.run(b);
        CHECK(r.test.failed_step() == Step::rail_off);
    }
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}

TEST_CASE("self test: a step that never settles fails at its timeout") {
    Run r;
    Board b;
    b.rail_dead = true;
    const unsigned windows = r.run(b);
    CHECK(r.test.done());
    CHECK_FALSE(r.test.passed());
    CHECK(r.test.failed_step() == Step::rail_only);
    CHECK(windows < 2u * config.step_timeout_windows + 10u);
    CHECK_FALSE(r.applied.enable);
}

TEST_CASE("self test: a restart begins again at the first step, and a finished test ignores it") {
    Run r;
    Board b;
    while (r.test.step() != Step::heater_on) {
        r.window(b);
    }
    r.test.restart();
    CHECK(r.test.step() == Step::zero);
    CHECK(r.test.offset_ma() == 0);
    r.applied = { false, 0 };
    CHECK(r.run(b) == 17);
    CHECK(r.test.passed());
    CHECK(r.test.offset_ma() == 120);
    r.test.restart();
    CHECK(r.test.passed());
}

TEST_CASE("self test: a finished test keeps its verdict and its outputs off") {
    Run r;
    Board b;
    b.rail_off_ma = 3000;
    r.run(b);
    for (int i = 0; i < 10; ++i) {
        r.window(b);
    }
    CHECK(r.test.failed_step() == Step::rail_off);
    CHECK_FALSE(r.applied.enable);
    CHECK(r.applied.duty_permille == 0);
}
