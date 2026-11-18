/// @file
#include "gantry_squareness_phases.hpp"

constinit const EnumArray<PhaseGantrySquareness, PhaseResponses, PhaseGantrySquareness::_cnt> ClientResponses::gantry_squareness_responses {
    { PhaseGantrySquareness::intro, { Response::Continue, Response::Abort } },
        { PhaseGantrySquareness::preparing, {} },
#if HAS_GANTRY_SQUARENESS_FIXTURE()
        { PhaseGantrySquareness::insert_fixture_left, { Response::Continue, Response::Skip, Response::Abort } },
#else
        { PhaseGantrySquareness::remove_nozzles, { Response::Continue, Response::Abort } },
#endif
        { PhaseGantrySquareness::measuring, {} },
#if HAS_GANTRY_SQUARENESS_FIXTURE()
        { PhaseGantrySquareness::move_fixture_right, { Response::Continue, Response::Abort } },
#endif
        { PhaseGantrySquareness::result_ok, { Response::Continue } },
        { PhaseGantrySquareness::result_skewed, { Response::Continue, Response::Abort } },
        { PhaseGantrySquareness::align_gantry, { Response::Continue, Response::Abort } },
        { PhaseGantrySquareness::result_failed, { Response::Retry, Response::Abort } },
#if HAS_GANTRY_SQUARENESS_FIXTURE()
        { PhaseGantrySquareness::remove_fixture, { Response::Continue } },
#else
        { PhaseGantrySquareness::reinsert_nozzles, { Response::Continue } },
#endif
};
