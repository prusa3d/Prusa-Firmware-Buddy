/// @file
#pragma once

#include <cstdint>

/// Judges the HT controller's retry faults for one user target. The controller holds the heater for a while and
/// then retries, for ever. A single retry fault is not news. One that keeps coming back is: after max_failed rising
/// edges of the retry bits the latch is exhausted. It clears when the user changes the target, or when the retry
/// bits stay clear for worked_ms while a target is sent: the retry worked.
///
/// HAL-free, one call per controller status.
class HtcRetryLatch final {
public:
    struct Config {
        uint8_t max_failed; ///< rising edges of the retry bits until the latch is exhausted
        uint32_t worked_ms; ///< the retry bits clear this long with a target sent: the retry worked
    };

    /// Keeps a reference to the config, which must outlive the latch.
    constexpr explicit HtcRetryLatch(const Config &config)
        : config_(config) {}

    /// Once per controller status. retrying: a retry bit is set. target_sent: the controller has a heating target.
    void update(bool retrying, bool target_sent, uint32_t now_ms);

    /// The user changed the target: the count starts again
    void target_changed() { failed_ = 0; }

    /// The controller answers again after it was away: its retries meanwhile are not known, the count starts again
    void controller_returned() { failed_ = 0; }

    /// Rising edges of the retry bits so far, at most max_failed
    [[nodiscard]] uint8_t failed() const { return failed_; }

    /// The retries keep failing: the heater counts as held
    [[nodiscard]] bool exhausted() const { return failed_ >= config_.max_failed; }

private:
    const Config &config_;
    uint8_t failed_ { 0 };
    bool retrying_ { false }; ///< a retry bit was set at the previous status
    uint32_t clear_since_ms_ { 0 }; ///< the retry bits are clear, with a target sent, since then
};
