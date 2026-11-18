/// @file
#pragma once

#include <marlin_server_types/client_response.hpp>
#include <utils/enum_array.hpp>

#include <option/has_gantry_squareness_fixture.h>

struct SquarenessData {
    int16_t dy_um = 0; ///< Gantry skew (right minus left stop) [um]
};

#if HAS_GANTRY_SQUARENESS_FIXTURE()
/// Data of the phases asking for the fixture
struct FixturePromptData {
    bool not_detected = false; ///< Inserting: the last measurement did not detect the fixture
    bool still_inserted = false; ///< Removing: the last push still stopped at the fixture
};
#endif

enum class PhaseGantrySquareness : PhaseUnderlyingType {
    /// Introduction
    intro,

    /// Waiting while the printer prepares for the measurement
    preparing,

#if HAS_GANTRY_SQUARENESS_FIXTURE()
    /// Ask the user to put the fixture behind the left end of the gantry; without the fixture, the user skips to checking the gantry by hand
    insert_fixture_left,
#else
    /// Ask the user to empty the outermost docks
    remove_nozzles,
#endif

    /// Waiting while the printer measures the skew
    measuring,

#if HAS_GANTRY_SQUARENESS_FIXTURE()
    /// Ask the user to move the fixture behind the right end of the gantry
    move_fixture_right,
#endif

    /// The measured skew is within the limit
    result_ok,

    /// The measured skew exceeds the limit
    result_skewed,

    /// Guide the user through aligning the gantry, motors disabled
    align_gantry,

    /// The measurement failed
    result_failed,

#if HAS_GANTRY_SQUARENESS_FIXTURE()
    /// Ask the user to remove the fixture
    remove_fixture,
#else
    /// Ask the user to put the nozzles back into the outermost docks
    reinsert_nozzles,
#endif

    _cnt,
    _last = _cnt - 1
};

namespace ClientResponses {
extern constinit const EnumArray<PhaseGantrySquareness, PhaseResponses, PhaseGantrySquareness::_cnt> gantry_squareness_responses;
} // namespace ClientResponses

constexpr inline ClientFSM client_fsm_from_phase(PhaseGantrySquareness) { return ClientFSM::GantrySquareness; }
