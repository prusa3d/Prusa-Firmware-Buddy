/// @file
#pragma once

#include <cstdint>

/// Dead-man's switch on the master's activity counter. The master changes the counter with every command it writes.
/// A counter that stops changing means the master is gone, while the heater may still run on its last target.
///
/// The silence is a saturating 8-bit count of control windows. A flipped bit in the count trips the switch early
/// (safe) or late by at most the limit. A flipped activity value looks like one change and gives the master one more
/// timeout.
///
/// HAL-free, one call per control window.
class DeadMan final {
public:
    /// The activity value of the command held this window. A changed value restarts the count.
    constexpr void window(uint16_t activity) {
        if (!have_activity_ || activity != activity_) {
            have_activity_ = true;
            activity_ = activity;
            silent_windows_ = 0;
        } else if (silent_windows_ < UINT8_MAX) {
            ++silent_windows_;
        }
    }

    /// True once the activity has not changed for limit_windows windows. The limit is a parameter so that the
    /// caller passes its configuration constant and no copy of it lives here.
    [[nodiscard]] constexpr bool tripped(uint8_t limit_windows) const {
        return have_activity_ && silent_windows_ >= limit_windows;
    }

    [[nodiscard]] constexpr uint8_t silent_windows() const { return silent_windows_; }

private:
    uint16_t activity_ { 0 };
    bool have_activity_ { false };
    uint8_t silent_windows_ { 0 };
};
