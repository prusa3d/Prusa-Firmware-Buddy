/**
 * @file
 */
#include "../common/sound.hpp"
#include "PrusaGcodeSuite.hpp"
#include "M862_common.hpp"
#include "../../lib/Marlin/Marlin/src/gcode/parser.h"
#include "gcode_info.hpp"

#ifdef PRINT_CHECKING_Q_CMDS

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M862.5: Check gcode level <a href="https://reprap.org/wiki/G-code#M862.5:_Gcode_level">M862.5: Gcode level</a>
 *
 *#### Usage
 *
 *    M862.5 [ Q | P ]
 *
 *#### Parameters
 *
 *
 * ## Parameters
 *
 * - `Q` - Print current gcode level
 * - `P` - Gcode level
 */
void PrusaGcodeSuite::M862_5() {
    if (parser.boolval('Q')) {
        SERIAL_ECHO_START();
        char temp_buf[sizeof("  M862.5 P0123456789")];
        snprintf(temp_buf, sizeof(temp_buf), PSTR("  M862.5 P%lu"), GCodeInfo::gcode_level);
        SERIAL_ECHO(temp_buf);
        SERIAL_EOL();
        return;
    }

    if (parser.seenval('P') && m862::should_enforce_runtime_check()) {
        if (parser.value_ulong() > GCodeInfo::gcode_level) {
            buddy::gcode_compatibility::CompatibilityReport report;
            report.failed_general_checks.set(buddy::gcode_compatibility::GeneralCheck::gcode_level);
            (void)m862::enforce_gcode_compatibility(report);
        }
    }
}

/** @}*/

#endif
