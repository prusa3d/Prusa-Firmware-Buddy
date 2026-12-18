/**
 * @file
 */
#include "../common/sound.hpp"
#include "PrusaGcodeSuite.hpp"
#include "M862_common.hpp"
#include "M862_parse.hpp"
#include "../../lib/Marlin/Marlin/src/gcode/parser.h"
#include "gcode_info.hpp"
#include <version/version.hpp>
#include <algorithm>
#include <cstring>

#ifdef PRINT_CHECKING_Q_CMDS

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M862.4: Check firmware version <a href="https://reprap.org/wiki/G-code#M862.4:_Firmware_version">M862.4: Firmware version</a>
 *
 *#### Usage
 *
 *    M862.4 [ Q | P "<string>" ]
 *
 *#### Parameters
 *
 * - `Q` - Print the current firmware version
 * - `P "<string>"` - Check current firmware version
 */
void PrusaGcodeSuite::M862_4() {
    const auto parsed = m862_parse::parse_string_p_command(parser.command_ptr);

    if (parsed.has_q) {
        SERIAL_ECHO_START();
        char temp_buf[sizeof("  M862.4 P0123456789")];
        char version_buffer[8] {};
        version::fill_project_version_no_dots(version_buffer, sizeof(version_buffer));
        snprintf(temp_buf, sizeof(temp_buf), PSTR("  M862.4 P%s"), version_buffer);
        SERIAL_ECHO(temp_buf);
        SERIAL_EOL();
        return;
    }

    if (parsed.p_str.has_value() && m862::should_enforce_runtime_check()) {
        const std::string_view ver = m862_parse::trim(*parsed.p_str);
        if (!ver.empty()) {
            char version_buf[32] {};
            const size_t len = std::min(ver.size(), sizeof(version_buf) - 1);
            memcpy(version_buf, ver.data(), len);
            if (!GCodeInfo::is_up_to_date(version_buf)) {
                buddy::gcode_compatibility::CompatibilityReport report;
                report.failed_general_checks.set(buddy::gcode_compatibility::GeneralCheck::minimum_fw_version);
                (void)m862::enforce_gcode_compatibility(report);
            }
        }
    }
}

/** @}*/

#endif
