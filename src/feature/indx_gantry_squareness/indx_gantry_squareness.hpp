/// @file
#pragma once

#include <option/has_gantry_squareness_fixture.h>

namespace indx_gantry_squareness {

/// Maximum gantry skew between the two measurement points still considered square [mm]
inline constexpr float dy_limit_mm = 0.5f;

enum class WizardResult {
    passed, ///< The gantry was square right away
    realigned, ///< The user aligned the gantry, then it passed
#if HAS_GANTRY_SQUARENESS_FIXTURE()
    skipped, ///< The user has no fixture and checked the gantry by hand instead
#endif
    aborted, ///< Did not pass; the selftest invocation is marked aborted
};

/// Gantry squareness wizard (M1988): measures the skew as the difference of
/// two stall stops at the opposite ends of the gantry. With the fixture, it pushes
/// the gantry back against a fixture the user puts behind its left end, then its
/// right end. Otherwise, it asks the user to empty the outermost docks and stalls
/// the empty head against them.
/// A skewed gantry walks the user through aligning it and measures again.
/// Persists the pass/fail result to selftest_result_gantry_squareness.
/// A user without the fixture can skip the measurement and check the gantry by hand,
/// which persists as skipped, unless a measurement passed before.
WizardResult run_wizard();

#if !HAS_GANTRY_SQUARENESS_FIXTURE()
/// The same measurement without GUI (M1988 S), for unattended testing.
/// Does not touch the stored result; the result goes to the log.
void run_silent();
#endif

} // namespace indx_gantry_squareness
