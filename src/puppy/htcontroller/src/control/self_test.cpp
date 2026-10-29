/// @file
#include "self_test.hpp"

#include <algorithm>

void SelfTest::enter(Step step) {
    step_ = step;
    windows_in_step_ = 0;
    measured_ = 0;
    sum_ma_ = 0;
}

void SelfTest::fail(int32_t ma) {
    failed_step_ = step_;
    failed_ma_ = ma;
    step_ = Step::failed;
}

void SelfTest::restart() {
    if (!done()) {
        enter(Step::zero);
        offset_ma_ = 0;
    }
}

bool SelfTest::settled(const Input &in) const {
    if (windows_in_step_ <= config_.settle_windows) {
        return false;
    }
    switch (step_) {
    case Step::rail_only:
    case Step::heater_on:
        return in.rail_settled;
    case Step::rail_off:
    case Step::zero:
    case Step::all_off:
    case Step::passed:
    case Step::failed:
        return true;
    }
    return true;
}

SelfTest::Output SelfTest::update(const Input &in) {
    if (done()) {
        return output_of(step_, config_.duty_permille);
    }
    // The zero step reads the offset itself, so it is judged raw. The latch cannot be asserted with nothing driven.
    const int32_t ma = in.rail_ma - offset_ma_;
    if (in.hw_latch_active) {
        fail(ma);
        return output_of(step_, config_.duty_permille);
    }
    windows_in_step_ = static_cast<uint8_t>(std::min<unsigned>(windows_in_step_ + 1U, UINT8_MAX));
    if (windows_in_step_ > config_.step_timeout_windows) {
        fail(ma);
        return output_of(step_, config_.duty_permille);
    }
    if (settled(in)) {
        bool step_done = false;
        switch (step_) {
        case Step::zero:
            // Nothing is driven, so this is the amplifier's offset: anything larger is current, and a current
            // that flows with both switches off would be subtracted from every later step
            sum_ma_ += in.rail_ma;
            if (++measured_ >= config_.measure_windows) {
                const int32_t average = sum_ma_ / config_.measure_windows;
                if (average > config_.off_max_ma) {
                    fail(average);
                } else {
                    offset_ma_ = average;
                    step_done = true;
                }
            }
            break;
        case Step::heater_on:
            if (in.rail_max_ma - offset_ma_ > config_.peak_max_ma) {
                fail(in.rail_max_ma - offset_ma_);
                break;
            }
            sum_ma_ += ma;
            if (++measured_ >= config_.measure_windows) {
                const int32_t average = sum_ma_ / config_.measure_windows;
                if (average < config_.on_min_ma || average > config_.on_max_ma) {
                    fail(average);
                } else {
                    step_done = true;
                }
            }
            break;
        case Step::rail_only:
        case Step::rail_off:
        case Step::all_off:
            // Judged every window: current here is a switch conducting on its own, which must not last a window
            if (ma > config_.off_max_ma) {
                fail(ma);
            } else if (++measured_ >= config_.measure_windows) {
                step_done = true;
            }
            break;
        case Step::passed:
        case Step::failed:
            break;
        }
        if (step_done) {
            enter(next(step_));
        }
    }
    return output_of(step_, config_.duty_permille);
}
