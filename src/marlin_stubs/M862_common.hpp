#pragma once

#include <feature/compatibility_checks/gcode_compatibility.hpp>

namespace m862 {

/// \returns true if M862.x check parameters should be enforced at runtime
/// (e.g. serial / remote G-code stream rather than a media print already checked by PrintPreview)
bool should_enforce_runtime_check();

/// Notifies the serial host of a failed G-Code check, discards any queued commands behind
/// the current command, and aborts the active serial print if one has started.
void abort_serial_print(const char *reason);

/// Evaluates failed G-Code compatibility checks against the printer's configured HWCheck
/// severities, prompts the user via ClientFSM::PrintPreview when needed, and aborts the
/// serial print if rejected or fatal.
/// \returns true if printing may proceed, false if aborted
[[nodiscard]] bool enforce_gcode_compatibility(const buddy::gcode_compatibility::CompatibilityReport &report);

} // namespace m862
