/// @file
/// Lets the printer be started and warmed up in a room that is colder than the MINTEMP limits,
/// without giving up the detection of disconnected thermistors.
#pragma once

#include <cstdint>
#include <option/has_cold_start.h>

namespace buddy::cold_start {

/// Bed readings below this are a disconnected thermistor even in a cold room.
/// (Bed table: -20 °C is 4 ADC counts away from an open input, there is no room to go lower.)
inline constexpr int16_t bed_sensor_fault_temp = -20;

/// Bed heater PWM limit while the bed is below BED_MINTEMP
inline constexpr uint8_t bed_warmup_max_pwm = 127;

#if HAS_COLD_START()

/// Evaluates the sensors. To be called from the marlin server task.
void step();

/// \returns whether ERR_TEMPERATURE_CHAMBER_MINTEMP should be raised
bool chamber_fault();

/// \returns whether the bed may be heated from below BED_MINTEMP. Safe to call from an ISR.
bool mintemp_relaxed();

/// \returns whether the nozzle heater has to stay off because the hotend is too cold for its thermistor to be supervised
bool nozzle_locked();

#else

inline bool mintemp_relaxed() { return false; }
inline bool nozzle_locked() { return false; }

#endif

} // namespace buddy::cold_start
