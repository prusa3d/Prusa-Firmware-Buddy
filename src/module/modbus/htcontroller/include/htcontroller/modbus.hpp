/// @file
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/// This file defines MODBUS register files, to be shared between client and server.
/// Resist the temptation to make this type-safe in any way! This is only used for
/// memory layout and should consist of 16-bit values, arrays and structures of such.
/// To ensure proper synchronization, you must always read/write entire register files.

namespace htcontroller::modbus {

/// Number of heater fans
static constexpr size_t fan_count = 2;

/// Temperatures are transferred in decidegrees Celsius; this value marks a reading
/// that is not available (sensor missing, not measured yet, ...).
static constexpr uint16_t temperature_invalid = 0xFFFF;

/// Highest temperature a valid reading can carry; a hotter one is reported as this,
/// never as temperature_invalid.
static constexpr uint16_t temperature_max = temperature_invalid - 1;

/// Control::fan_pwm value handing the fan speed to the controller (full speed while
/// the chamber is heating, off otherwise). Deliberately not 0, so a zeroed register
/// file commands the fans off rather than silently giving them up. After the
/// heating stops each fan keeps at least the duty it ran at until the heater has
/// cooled.
static constexpr uint16_t fan_pwm_auto = 0xFFFF;

/// Highest Control::chamber_target_temp the master may ask for (decidegree Celsius,
/// 60 °C); the master clamps its writes to it.
static constexpr uint16_t chamber_target_temp_max = 600;

/// MODBUS register file for reporting current status of the HT controller to xlBuddy.
/// xlBuddy reports chamber_temp_corrected_dc as the chamber temperature; chamber_temp_dc is the bare sensor.
struct Status {
    static constexpr uint16_t address = 0x8000;

    uint16_t node_state; ///< see node_state_* constants
    uint16_t uptime_s; ///< seconds since the application started, wraps
    uint16_t fault_flags; ///< bitfield of fault flags, 0 when healthy
    uint16_t chamber_temp_dc; ///< chamber thermistor reading, uncorrected (decidegree Celsius, temperature_invalid when unavailable)
    uint16_t chamber_temp_corrected_dc; ///< chamber air temperature at the print area: chamber_temp plus a share, set by the bed Z position, of the bed's rise over it; the value the controller regulates (decidegree Celsius, temperature_invalid when unavailable)
    uint16_t outlet_temp_dc; ///< heater outlet air temperature, the lower of the two heater sensors (decidegree Celsius, temperature_invalid when unavailable)
    uint16_t ribs_temp_dc; ///< heater ribs temperature, the higher of the two heater sensors (decidegree Celsius, temperature_invalid when unavailable)
    std::array<uint16_t, fan_count> fan_rpm; ///< heater fan speed (RPM)
    std::array<uint16_t, fan_count> fan_pwm; ///< heater fan duty actually applied (0-255)
    uint16_t heater_pwm; ///< heater duty actually applied (0-255)
    uint16_t heater_avg_power; ///< average heater duty since the previous Status read (0-1000, permille of full power)
    uint16_t heater_peak_current; ///< highest heater current since the previous Status read (mA)
    uint16_t heater_avg_current; ///< average heater current since the previous Status read (mA). On a PTC element the current gives the power, the duty does not.
};

/// MODBUS register file with the commands from xlBuddy to the HT controller.
/// The controller runs the heating loop itself; xlBuddy only provides the targets and limits.
struct Control {
    static constexpr uint16_t address = 0x9000;

    uint16_t chamber_target_temp; ///< chamber target temperature (decidegree Celsius), 0 = heating off, at most chamber_target_temp_max
    uint16_t heater_pwm_max; ///< upper limit of the heater duty the controller may apply (0-255)
    std::array<uint16_t, fan_count> fan_pwm; ///< heater fan PWM (0-255), or fan_pwm_auto to let the controller decide
    uint16_t bed_z_position; ///< current bed Z position (mm); with bed_temp it corrects the chamber thermistor
    uint16_t bed_target_temp; ///< bed target temperature (decidegree Celsius), 0 = off
    uint16_t bed_temp; ///< measured bed temperature (decidegree Celsius, temperature_invalid when unavailable)

    /// A value that changes with every write, so the controller can tell that
    /// xlBuddy is alive. A value that stops changing means the master is dead
    /// in some way and the controller can act accordingly.
    uint16_t activity;
};

// Values for Status::node_state
static constexpr uint16_t node_state_initializing = 0;
static constexpr uint16_t node_state_operational = 1;

// Bits of Status::fault_flags. Each holds the heater off unless noted; the fans keep their policy.
static constexpr uint16_t fault_overtemp = 0x01; ///< a sensor reached the trip temperature, until reset
static constexpr uint16_t fault_sensor = 0x02; ///< a sensor read open or shorted, debounced (raise and hold time). Clears by itself. The heater is cut at every bad reading.
static constexpr uint16_t fault_link = 0x04; ///< no new Control activity for too long after a first command, clears by itself
static constexpr uint16_t fault_hw_overcurrent = 0x08; ///< the hardware over-current latch tripped, until reset
static constexpr uint16_t fault_fw_overcurrent = 0x10; ///< the firmware over-current limit tripped, until reset
static constexpr uint16_t fault_hw_latch_active = 0x20; ///< the hardware over-current latch is asserted right now
static constexpr uint16_t fault_outlet_hot = 0x40; ///< the heater outlet air is above its limit (set at the hold, cleared at the release temperature); the heater is held off while set
static constexpr uint16_t fault_sensors_swapped = 0x80; ///< outlet and ribs sensors swapped, until reset. Report only: the controller orders them by reading.
static constexpr uint16_t fault_no_load = 0x100; ///< the duty ran and no current flowed; clears by itself for a retry
static constexpr uint16_t fault_heater_stuck = 0x200; ///< current flowed at duty 0, until reset. The 24 V rail is off, fans included.
static constexpr uint16_t fault_no_rise = 0x400; ///< the heater was powered and its sensors did not read above the chamber air, until reset
static constexpr uint16_t fault_fan = 0x800; ///< the fan over the element (fan 0) was commanded and did not turn, until reset
static constexpr uint16_t fault_reference = 0x1000; ///< the ADC reference (VDDA) is out of range or the ADC scan restarted lately. No measurement can be trusted. Clears by itself.
static constexpr uint16_t fault_self_test = 0x2000; ///< a power switch failed the start-up test. The heater and the 24 V rail are off, fans included, until reset.

/// Every bit above. A new bit goes here and into exactly one of the classes below.
static constexpr uint16_t fault_all_mask = fault_overtemp | fault_sensor | fault_link | fault_hw_overcurrent
    | fault_fw_overcurrent | fault_hw_latch_active | fault_outlet_hot | fault_sensors_swapped | fault_no_load
    | fault_heater_stuck | fault_no_rise | fault_fan | fault_reference | fault_self_test;

/// The bits that hold the heater off until the controller is reset
static constexpr uint16_t fault_latched_mask = fault_overtemp | fault_hw_overcurrent | fault_fw_overcurrent
    | fault_heater_stuck | fault_no_rise | fault_fan | fault_self_test;

/// The latched bits the master keeps once seen, also over a restart of the controller, until the master itself
/// restarts: the power switch faults. The controller tests its switches at every start and can report them clean
/// again, and a switch that failed once is not trusted.
static constexpr uint16_t fault_kept_by_master_mask = fault_heater_stuck | fault_self_test;
static_assert((fault_kept_by_master_mask & ~fault_latched_mask) == 0, "only a latched bit can be kept");

/// The bits that hold the heater off for a while, then the controller retries, for ever
static constexpr uint16_t fault_retry_mask = fault_no_load;

/// The bits that hold the heater off while their cause lasts, and clear by themselves
static constexpr uint16_t fault_held_mask = fault_sensor | fault_link | fault_reference;

/// The bits that only inform. The outlet hold is part of the regulation, the hardware latch has its latched bit.
static constexpr uint16_t fault_info_mask = fault_hw_latch_active | fault_outlet_hot | fault_sensors_swapped;

static_assert((fault_latched_mask & fault_retry_mask) == 0 && (fault_latched_mask & fault_held_mask) == 0
        && (fault_latched_mask & fault_info_mask) == 0 && (fault_retry_mask & fault_held_mask) == 0
        && (fault_retry_mask & fault_info_mask) == 0 && (fault_held_mask & fault_info_mask) == 0,
    "each fault bit is in one class only");
static_assert((fault_latched_mask | fault_retry_mask | fault_held_mask | fault_info_mask) == fault_all_mask,
    "each fault bit is in a class");

} // namespace htcontroller::modbus
