/**
 * @file
 */
#include "../common/sound.hpp"
#include "PrusaGcodeSuite.hpp"
#include "M862_common.hpp"
#include <Marlin/src/gcode/parser.h>
#include <Marlin/src/module/motion.h>
#include <config_store/store_instance.hpp>
#include <utils/string_builder.hpp>
#include <option/has_toolchanger.h>
#include <bsod.h>
#include <cmath>
#include <optional>

#ifdef PRINT_CHECKING_Q_CMDS

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M862.1: Check nozzle properties <a href="https://reprap.org/wiki/G-code#M862.1:_Check_nozzle_diameter">M862.1: Check nozzle diameter</a>
 *
 *#### Usage
 *
 *    M862.1 [ Q | T | P | A | F ]
 *
 *#### Parameters
 *
 * - `Q` - Print the current nozzle configuration
 * - `T` - Target extruder
 * - `P` - Check diameter of the nozzle
 * - `A` - Abrasive resistent / hardened nozzle
 * - `F` - High-Flow nozzle
 */
void PrusaGcodeSuite::M862_1() {
    if (parser.boolval('Q')) {
        // Get for which tool
        if (std::holds_alternative<NoTool>(PhysicalToolIndex::currently_selected())) {
            fatal_error("cannot do M862.1 with no picked tool", "PrusaGcodeSuite");
        }
        const uint8_t default_tool = std::get<PhysicalToolIndex>(PhysicalToolIndex::currently_selected()).to_raw();
        uint8_t tool = parser.byteval('T', default_tool);

        // Fetch diameter from EEPROM
        if (tool < PhysicalToolIndex::count) {
            const auto physical_tool = PhysicalToolIndex::from_raw(tool);
            SERIAL_ECHO_START();
            ArrayStringBuilder<64> sb;
            sb.append_printf("  M862.1 T%u P%.2f A%i F%i", tool, static_cast<double>(config_store().get_nozzle_diameter(physical_tool)), config_store().get_nozzle_is_hardened(physical_tool), config_store().get_nozzle_is_high_flow(tool));
            SERIAL_ECHO(sb.str());
            SERIAL_EOL();
        }
        return;
    }

    const std::optional<float> expected_diameter = parser.seenval('P') ? std::optional<float>(parser.value_float()) : std::nullopt;
    const std::optional<bool> requires_hardened = parser.seenval('A') ? std::optional<bool>(parser.value_bool()) : std::nullopt;
    const std::optional<bool> requires_high_flow = parser.seenval('F') ? std::optional<bool>(parser.value_bool()) : std::nullopt;

    if ((!expected_diameter && !requires_hardened && !requires_high_flow) || !m862::should_enforce_runtime_check()) {
        return;
    }

    using Check = buddy::gcode_compatibility::VirtualToolCheck;
    buddy::gcode_compatibility::CompatibilityReport report;

    const uint8_t tool = parser.byteval('T', 0);
    if (tool >= VirtualToolIndex::count) {
        report.failed_virtual_tool_checks[VirtualToolIndex::from_raw(0)].set(Check::correct_tool);
        (void)m862::enforce_gcode_compatibility(report);
        return;
    }

    const auto virtual_tool = VirtualToolIndex::from_raw(tool);
    const auto physical_tool = virtual_tool.to_physical();
    if (!physical_tool.is_enabled()) {
        report.failed_virtual_tool_checks[virtual_tool].set(Check::correct_tool);
        (void)m862::enforce_gcode_compatibility(report);
        return;
    }

    auto &fails = report.failed_virtual_tool_checks[virtual_tool];
    if (expected_diameter.has_value() && std::isfinite(*expected_diameter)
        && std::abs(*expected_diameter - config_store().get_nozzle_diameter(physical_tool)) > 0.001f) {
        fails.set(Check::nozzle_diameter);
    }
    if (requires_hardened.value_or(false) && !config_store().get_nozzle_is_hardened(physical_tool)) {
        fails.set(Check::nozzle_hardened);
    }
    if (requires_high_flow.value_or(false) && !config_store().get_nozzle_is_high_flow(physical_tool)) {
        fails.set(Check::nozzle_high_flow);
    }

    (void)m862::enforce_gcode_compatibility(report);
}

/** @}*/

#endif
