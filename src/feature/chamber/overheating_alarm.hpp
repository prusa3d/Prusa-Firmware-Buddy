#pragma once

namespace buddy {

/// Warnings and the print abort for the overheating protection of FanCooling.
/// Each warning is shown once per episode; the episode ends when both flags drop.
/// Runs in the marlin server task, so it calls marlin_server directly.
class ChamberOverheatingAlarm final {
public:
    /// Call once per regulation step with the FanCooling flags.
    /// Returns true when the critical abort was issued in this step.
    bool step(bool overheating, bool critical);

private:
    bool overheating_warning_shown_ = false;
    bool critical_warning_shown_ = false;
};

} // namespace buddy
