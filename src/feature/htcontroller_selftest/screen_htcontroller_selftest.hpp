/// @file
#pragma once

#include <marlin_server_types/fsm/htcontroller_selftest_phases.hpp>
#include <screen_fsm.hpp>

class ScreenHtControllerSelftest final : public ScreenFSM {
public:
    ScreenHtControllerSelftest();
    ~ScreenHtControllerSelftest();

    inline PhaseHtControllerSelftest get_phase() const {
        return GetEnumFromPhaseIndex<PhaseHtControllerSelftest>(fsm_base_data.GetPhase());
    }

protected:
    void create_frame() final;
    void destroy_frame() final;
    void update_frame() final;
};
