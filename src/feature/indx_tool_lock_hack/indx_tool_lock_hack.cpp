/// @file
#include "indx_tool_lock_hack.hpp"

#include <module/planner.h>
#include <module/prusa/toolchanger.h>
#include <module/temperature.h>

namespace buddy {

namespace {

    /// Forward travel that carries the latch past the release from wherever the lock stopped
    /// (5.7 mm worst case + 2 mm margin, Bondtech INDX v1 numbers converted to our E units)
    constexpr float GUARD_DISTANCE_MM = 7.9f;

    /// The injected travel pushes molten filament through the nozzle, so it runs at a purge-like speed
    constexpr float GUARD_EXTRUDE_FEEDRATE_MM_S = 5.f;

} // namespace

INDXToolLockHack &indx_tool_lock_hack() {
    static INDXToolLockHack instance;
    return instance;
}

INDXToolLockHack::INDXToolLockHack() {
    // We don't remember how things were the last print run, assume we need the hack
    rearm();
}

void INDXToolLockHack::rearm() {
    extrusion_needed_mm_ = GUARD_DISTANCE_MM;
}

void INDXToolLockHack::track_extruder_move(PhysicalToolIndex tool, float delta_e, Badge<Planner>) {
    if (!is_armed()) {
        return;
    }

    // Cold, the motor skips against the frozen plug instead of moving the latch.
    // Cold extrusion prevention drops the move anyway, so there is nothing to count or guard.
    if (thermalManager.tooColdToExtrude(tool)) {
        return;
    }

    if (delta_e >= 0) {
        extrusion_needed_mm_ -= delta_e;
        return;
    }

    // Retraction: inject the missing forward travel and take it back, the E position stays as it was
    const auto old_pos = planner.position_float;

    const PlannerHints hints {
        .move {
            // If we can retract, assume we can also deretract
            .extrusion_safety_checks = false,
            .ignore_e_factor = true,
            .is_service_extruder_move = true,
        },
    };

    // No recursion: service moves are not tracked
    planner.buffer_segment(old_pos + xyze_pos_t { .e = extrusion_needed_mm_ }, GUARD_EXTRUDE_FEEDRATE_MM_S, tool, hints);
    planner.buffer_segment(old_pos, PrusaToolChanger::E_FULL_OPEN_FEEDRATE, tool, hints);

    extrusion_needed_mm_ = 0;

    // No need for any sync_position, we've returned to the original location
}

} // namespace buddy
