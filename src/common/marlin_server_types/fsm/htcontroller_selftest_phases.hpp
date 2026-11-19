/// @file
#pragma once

#include <marlin_server_types/client_response.hpp>
#include <utils/enum_array.hpp>

#include <cstdint>

/// Data of the phases that wait for a chamber temperature
struct HtControllerSelftestTemperatureData {
    int8_t current_c = 0; ///< Chamber thermistor reading
    int8_t wanted_c = 0; ///< Reading the phase waits for
    uint16_t time_left_s = 0; ///< Time until the phase fails
};

/// Data of the failed phase
enum class HtControllerSelftestFailure : uint8_t {
    not_ready, ///< The controller does not answer or a sensor has no reading
    heater_fault, ///< The controller reports a fault that holds the heater
    fan, ///< The heater fan speed is out of range
    cooldown, ///< The chamber did not cool down in time
    no_heating, ///< No sensor rose in time
    chamber_sensor, ///< The chamber sensor did not rise in time
    heater_sensor, ///< One of the two heater sensors did not rise in time
};

enum class PhaseHtControllerSelftest : PhaseUnderlyingType {
    /// The heater fan runs at full speed and its speed is measured
    fan_check,

    /// Waiting for a warm chamber to cool down
    cooldown,

    /// Ask the user to close the enclosure
    close_enclosure,

    /// The chamber is heated and the sensors are watched
    heating,

    /// Shown until the user confirms the reason of the failure
    failed,

    _cnt,
    _last = _cnt - 1
};

namespace ClientResponses {
extern constinit const EnumArray<PhaseHtControllerSelftest, PhaseResponses, PhaseHtControllerSelftest::_cnt> htcontroller_selftest_responses;
} // namespace ClientResponses

constexpr inline ClientFSM client_fsm_from_phase(PhaseHtControllerSelftest) { return ClientFSM::HtControllerSelftest; }
