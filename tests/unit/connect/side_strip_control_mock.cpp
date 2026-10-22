#include <feature/activity_tracker/activity_tracker.hpp>
#include <leds/side_strip_handler.hpp>

namespace leds {

SideStripHandler::SideStripHandler() {}

SideStripHandler &SideStripHandler::instance() {
    static SideStripHandler instance;
    return instance;
}

uint8_t side_max_brightness = 0;
void SideStripHandler::set_max_brightness(uint8_t set) {
    side_max_brightness = set;
}

} // namespace leds

namespace buddy {

ActivityTracker &ActivityTracker::instance() {
    static ActivityTracker instance;
    return instance;
}

void ActivityTracker::activity_ping() {
}

} // namespace buddy
