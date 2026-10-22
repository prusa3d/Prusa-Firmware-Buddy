/// @file
#pragma once

#include <atomic>
#include <cstdint>

namespace buddy {

/// Tracks when the user last interacted with the printer.
/// Everything that reacts to inactivity asks this, so they all agree on when it starts.
/// Safe to call from any thread.
class ActivityTracker {
public:
    static ActivityTracker &instance();

    /// Call on user interaction, it postpones the idle state.
    void activity_ping();

    /// True when nobody has interacted with the printer for a while.
    bool is_idle() const;

private:
    static constexpr uint32_t idle_timeout_s = 120;

    /// ticks_s() of the last activity, the seconds counter does not overflow in practice
    std::atomic<uint32_t> last_activity_s_ = 0;
};

} // namespace buddy
