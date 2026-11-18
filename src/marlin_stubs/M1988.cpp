#include <option/has_gantry_squareness_check.h>
#include <option/has_gantry_squareness_fixture.h>
#include <marlin_stubs/PrusaGcodeSuite.hpp>
#include <feature/indx_gantry_squareness/indx_gantry_squareness.hpp>
#include <gcode/gcode.h>

static_assert(HAS_GANTRY_SQUARENESS_CHECK());

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M1988: Gantry squareness check
 *
 * Measures the gantry skew and runs the result wizard. The printer either
 * stalls the empty head against the outermost INDX docks, or pushes the gantry
 * back against a fixture the user puts behind one end, then the other.
 * Without the fixture, the user can skip to checking the gantry by hand.
 *
 *#### Usage
 *
 *    M1988 [ S ]
 *
 *#### Parameters
 *
 * - `S` - Silent: no GUI and no stored result, just measure and log the result. Refused with the fixture, which needs the user.
 */
void PrusaGcodeSuite::M1988() {
    if (parser.seen('S')) {
#if HAS_GANTRY_SQUARENESS_FIXTURE()
        SERIAL_ERROR_MSG("M1988 S is not available with the fixture");
#else
        indx_gantry_squareness::run_silent();
#endif
        return;
    }
    indx_gantry_squareness::run_wizard();
}

/** @}*/
