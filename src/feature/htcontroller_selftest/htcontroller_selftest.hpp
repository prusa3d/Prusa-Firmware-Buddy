/// @file
#pragma once

namespace htcontroller_selftest {

/// Whether the printer has a chamber heater to test. A heater that stopped answering still counts: its test is
/// still required and fails. Without a heater the test is not offered and its stored result is not read.
/// Any thread.
[[nodiscard]] bool is_required();

/// Selftest of the XL chamber heater (M1989).
///
/// Runs the heater fan and checks its speed. Lets a chamber that is too warm cool down, with the enclosure fan if
/// there is one. Asks the user to close the enclosure, then heats the chamber and the bed and passes once the
/// chamber sensor and both heater sensors rose enough above their start values.
/// A fault of the heater or the time limit fails the test.
///
/// Stores the result as the chamber heater selftest result. It is failed while the test runs. An abort by the user
/// puts the previous result back and marks the selftest invocation as aborted. The chamber and bed targets are
/// restored on every exit. A manual heater fan duty is ended, the fan is left to the controller.
/// Marlin thread only.
void run_wizard();

} // namespace htcontroller_selftest
