/// @file
#include "sensor_report.hpp"

bool SensorReport::update(bool sensor_bad, uint32_t now_ms) {
    if (sensor_bad) {
        if (!bad_) {
            bad_ = true;
            bad_since_ms_ = now_ms;
        }
        bad_last_ms_ = now_ms;
        if (static_cast<uint32_t>(now_ms - bad_since_ms_) >= config_.raise_ms) {
            reported_ = true;
        }
    } else {
        bad_ = false;
        if (reported_ && static_cast<uint32_t>(now_ms - bad_last_ms_) >= config_.hold_ms) {
            reported_ = false;
        }
    }
    return reported_;
}
