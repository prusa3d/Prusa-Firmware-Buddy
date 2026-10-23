#include "fan_monitor.hpp"

bool FanMonitor::update(const Input &in) {
    const bool expected = in.powered && in.duty >= config_.self_start_permille;
    expected_.update(expected, in.now_ms, config_.spinup_ms);
    const bool stalled = expected_.is_triggered() && in.rpm < config_.min_rpm;
    stalled_.update(stalled, in.now_ms, config_.hold_ms);
    return stalled_.is_triggered();
}
