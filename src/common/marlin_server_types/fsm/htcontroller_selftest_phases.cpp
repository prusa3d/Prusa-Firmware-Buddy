/// @file
#include "htcontroller_selftest_phases.hpp"

constinit const EnumArray<PhaseHtControllerSelftest, PhaseResponses, PhaseHtControllerSelftest::_cnt> ClientResponses::htcontroller_selftest_responses {
    { PhaseHtControllerSelftest::fan_check, {} },
    { PhaseHtControllerSelftest::cooldown, { Response::Abort } },
    { PhaseHtControllerSelftest::close_enclosure, { Response::Continue, Response::Abort } },
    { PhaseHtControllerSelftest::heating, { Response::Abort } },
    { PhaseHtControllerSelftest::failed, { Response::Continue } },
};
