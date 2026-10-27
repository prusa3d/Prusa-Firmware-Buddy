/// @file
#pragma once

#include <tool_index.hpp>
#include <utils/badge.hpp>

class PrusaToolChanger;
class Planner;

namespace buddy {

/// The extruder motor also drives the INDX head latch. The lock move on pickup can stop short of the
/// point where the latch leaves the activation gear (frozen plug, skipped steps, gear meshed a tooth late)
/// and a retraction from there opens the latch again, so the tool falls off.
/// Hot forward extruder travel carries the latch past that point. This class guards it: it counts the hot
/// forward travel after a pickup and, if a retraction comes sooner, injects the missing travel
/// (and takes it back) before it.
/// To be only called from the marlin thread
class INDXToolLockHack {

public:
    INDXToolLockHack();

    bool is_armed() const {
        return extrusion_needed_mm_ > 0;
    }

    /// Arms the hack; to be called after tool pickup
    void rearm(Badge<PrusaToolChanger>) {
        rearm();
    }

    /// Tracks a non-service extruder move of \p tool and possibly injects the hack
    void track_extruder_move(PhysicalToolIndex tool, float delta_e, Badge<Planner>);

private:
    void rearm();

private:
    /// Remaining distance to extrude before the hack becomes disarmed
    float extrusion_needed_mm_ = 0;
};

INDXToolLockHack &indx_tool_lock_hack();

}; // namespace buddy
