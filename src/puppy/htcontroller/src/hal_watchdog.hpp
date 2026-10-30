#pragma once

namespace hal::watchdog {

/// Configures the independent watchdog to the application's timeout and freezes it while the core is halted by a
/// debugger. Call it early: the IWDG is already counting when the application starts, the bootloader hands it over
/// running and the option bytes select the hardware watchdog.
void init();

} // namespace hal::watchdog
