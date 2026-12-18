#include "M862_common.hpp"

#include <Marlin/src/core/serial.h>
#include <Marlin/src/gcode/queue.h>
#include <common/fsm_base_types.hpp>
#include <common/marlin_server.hpp>
#include <fsm/print_preview_phases.hpp>

#ifdef PRINT_CHECKING_Q_CMDS

using namespace buddy::compatibility_checks;
using namespace buddy::gcode_compatibility;

namespace m862 {

bool should_enforce_runtime_check() {
    if (marlin_server::aborting_or_aborted()) {
        return false;
    }
    return marlin_server::is_serial_printing()
        || (marlin_server::printer_idle() && !marlin_server::printer_paused());
}

void abort_serial_print(const char *reason) {
    SERIAL_ERROR_START();
    SERIAL_ECHOPGM("G-Code check failed");
    if (reason && reason[0] != '\0') {
        SERIAL_ECHOPGM(": ");
        SERIAL_ECHO(reason);
    }
    SERIAL_EOL();

    // Standard host action command (matches SerialPrinting::abort / M118 A1 action:cancel)
    SERIAL_ECHOLNPGM("// action:cancel");

    queue.clear_pending();

    if (marlin_server::is_serial_printing()) {
        marlin_server::print_abort();
    }
}

bool enforce_gcode_compatibility(const CompatibilityReport &report) {
    const auto highest = report.highest_severity_failed_check();
    if (!highest.has_value()) {
        return true;
    }

    const auto level = highest->meta->evaluate_compatibility();
    if (level == CompatibilityLevel::fully_compatible) {
        return true;
    }

    static_assert(std::to_underlying(GeneralCheck::_cnt) <= 16);
    static_assert(std::to_underlying(VirtualToolCheck::_cnt) <= 16);

    fsm_print_preview::GCodeIncompatibleData data {};
    for (uint8_t i = 0; i < std::to_underlying(GeneralCheck::_cnt); ++i) {
        if (report.failed_general_checks.test(i)
            && ChecksTraits<GeneralCheck>::metadata[i].evaluate_compatibility() > CompatibilityLevel::fully_compatible) {
            data.general_checks_mask |= static_cast<uint16_t>(1U << i);
        }
    }

    for (VirtualToolIndex tool : VirtualToolIndex::all()) {
        for (uint8_t i = 0; i < std::to_underlying(VirtualToolCheck::_cnt); ++i) {
            if (report.failed_virtual_tool_checks[tool].test(i)
                && ChecksTraits<VirtualToolCheck>::metadata[i].evaluate_compatibility() > CompatibilityLevel::fully_compatible) {
                data.virtual_tool_checks_mask |= static_cast<uint16_t>(1U << i);
            }
        }
    }

    if (data.general_checks_mask == 0 && data.virtual_tool_checks_mask == 0) {
        return true;
    }

    const PhasesPrintPreview phase = (level >= CompatibilityLevel::fatal_incompatibility)
        ? PhasesPrintPreview::gcode_incompatible_fatal
        : PhasesPrintPreview::gcode_incompatible_warning;

    Response response;
    {
        marlin_server::FSM_Holder holder(phase, fsm::serialize_data(data));
        response = marlin_server::wait_for_response(phase);
    }

    if (response == Response::Print) {
        return true;
    }

    abort_serial_print(highest->meta->title);
    return false;
}

} // namespace m862

#endif
