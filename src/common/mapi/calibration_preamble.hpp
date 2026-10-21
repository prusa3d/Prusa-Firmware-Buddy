#pragma once

#include <inplace_function.hpp>
#include <mapi/parking.hpp>

#include <variant>

#include <option/has_toolchanger.h>

namespace mapi {

struct CalibrationPreamble {
    /// Motion step about to be performed; lets each wizard report its own FSM phase.
    enum class Step : uint8_t {
        moving_away, ///< lowering the bed for clearance
        homing, ///< homing XY
#if HAS_TOOLCHANGER()
        picking_tool, ///< picking a tool (ensure_picked when no tool is picked, PickTool when a different one is)
        parking_tool, ///< parking the picked tool (ensure_parked; PickTool when a different one is picked)
#endif
    };

    /// Where the moving_away step lowers the bed. Z only: XY may be unhomed at that point.
    /// The default trades hand clearance for travel time.
    ParkingPosition moving_away_position { .z = ParkingPosition::AtLeast { .absolute = 100 } };

#if HAS_TOOLCHANGER()
    enum class ToolPolicy : uint8_t {
        keep_as_is, ///< only home XY
        ensure_picked, ///< pick any tool when none is picked
        ensure_parked, ///< park the picked tool (e.g. dock calibration works with an empty head); a tool with an uncalibrated dock parks to the default dock position
    };

    /// Pick the tool, swapping out the picked one when it is different.
    /// The tool must be enabled (its dock calibrated), picking a disabled one is a fatal error.
    struct PickTool {
        PhysicalToolIndex tool;
    };

    std::variant<ToolPolicy, PickTool> tool_policy;
#endif

    const stdext::inplace_function<void(Step)> on_step;

    /// Makes subsequent XY moves safe regardless of a possibly unhomed/stale Z:
    /// - lowers the bed to moving_away_position
    /// - homes XY (precisely when a toolchange is about to follow)
    /// - picks/parks a tool per tool_policy.
    /// The on_step callback fires before each motion step so wizards can report their FSM phase.
    /// @return false when something fails (caller treats as abort)
    bool run() const;
};

} // namespace mapi
