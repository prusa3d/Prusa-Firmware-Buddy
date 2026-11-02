/// @file
#include "htc_retry_latch.hpp"

void HtcRetryLatch::update(bool retrying, bool target_sent, uint32_t now_ms) {
    if (retrying) {
        if (!retrying_ && failed_ < config_.max_failed) {
            ++failed_;
        }
        clear_since_ms_ = now_ms;
    } else if (!target_sent) {
        // Nothing asks for heat, so nothing proves that the heater works
        clear_since_ms_ = now_ms;
    } else if (static_cast<uint32_t>(now_ms - clear_since_ms_) >= config_.worked_ms) {
        failed_ = 0;
    }
    retrying_ = retrying;
}
