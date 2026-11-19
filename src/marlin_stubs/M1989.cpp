/// @file
#include <feature/htcontroller_selftest/htcontroller_selftest.hpp>
#include <marlin_stubs/PrusaGcodeSuite.hpp>

/** \addtogroup G-Codes
 * @{
 */

/**
 *### M1989: Chamber heater selftest
 *
 * Checks the fan of the chamber heater, then heats the chamber and the bed and
 * checks that the chamber sensor and both heater sensors rise. Asks the user to
 * close the enclosure first. Stores the result as the chamber heater selftest.
 *
 *#### Usage
 *
 *    M1989
 */
void PrusaGcodeSuite::M1989() {
    htcontroller_selftest::run_wizard();
}

/** @}*/
