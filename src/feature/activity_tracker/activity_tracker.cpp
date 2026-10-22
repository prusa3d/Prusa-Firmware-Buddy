/// @file
#include "activity_tracker.hpp"

#include <timing.h>

namespace buddy {

ActivityTracker &ActivityTracker::instance() {
    static ActivityTracker instance;
    return instance;
}

void ActivityTracker::activity_ping() {
    last_activity_s_ = ticks_s();
}

bool ActivityTracker::is_idle() const {
    return ticks_s() - last_activity_s_ >= idle_timeout_s;
}

} // namespace buddy
