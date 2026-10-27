/// @file
#include "reference_monitor.hpp"

bool ReferenceMonitor::update(const Input &in) {
    if (in.scan_restarts != restarts_) {
        restarts_ = in.scan_restarts;
        restart_ms_ = in.now_ms;
        restarted_ = true;
    } else if (restarted_ && static_cast<uint32_t>(in.now_ms - restart_ms_) >= config_.restart_hold_ms) {
        restarted_ = false;
    }
    const bool out_of_range = in.vdda_mv < config_.vdda_min_mv || in.vdda_mv > config_.vdda_max_mv;
    return out_of_range || restarted_;
}
