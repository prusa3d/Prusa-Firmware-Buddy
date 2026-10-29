/// @file
#pragma once

namespace hal::safety {

/// Locks the heater timer's configuration and routes the system fault signals into its break input. The lock is
/// the first write to the timer's BDTR register after reset, which is the only write that can set the LOCK bits:
/// whatever the first write puts there is frozen until the next reset. So this goes after the heater channel is
/// configured (the lock freezes its mode and polarity too) and before the PWM is started (the HAL's start writes
/// MOE into BDTR).
void lock_heater_timer();

/// Locks the heater pins' configuration where the silicon can lock it, and reads every lock and every locked
/// register back, the timer's included. Call once from the control task's init, after lock_heater_timer(), the
/// heater and the fans are set up. A read-back that does not match logs the register and resets the board: the
/// lock bits are write-once per reset, and a lock that does not take must not go unnoticed.
void lock_heater_hardware();

/// True while every heater register whose corruption could switch the heater on, or keep it on, holds its
/// configured value: the locked ones and the ones no lock covers. Reads only, cheap enough for the SysTick hook.
[[nodiscard]] bool heater_hardware_configured();

/// Logs the first register of that check that does not hold, with what it reads. For the diagnostics of a
/// withheld watchdog kick, before the watchdog reset. Reads only.
void log_heater_hardware_mismatch();

} // namespace hal::safety
