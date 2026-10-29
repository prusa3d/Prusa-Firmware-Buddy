/// @file
#pragma once

#include "PuppyModbus.hpp"

#include <array>
#include <atomic>
#include <freertos/mutex.hpp>
#include <htcontroller/modbus.hpp>
#include <optional>
#include <otp/types.hpp>
#include <pwm_utils.hpp>

namespace buddy::puppies {

/// Master-side driver for the XL chamber heater controller puppy.
///
/// The controller sits in the sixth dwarf dock and is optional: is_enabled()
/// reflects whether the puppy bootstrap discovered one and it still answers.
/// A controller that stops answering does not stop the printer; the puppy
/// task keeps retrying it and enables it again once it answers.
///
/// The controller runs the heating loop itself. xlBuddy sends it the targets and
/// limits (Control register file) and reads back the measurements (Status register
/// file). Setters and getters are lock-free and may be called from any task; the
/// bus traffic happens in refresh() from the puppy task, one Modbus access per call.
class HtController final {
public:
    /// Last status the controller sent, converted to application units.
    struct Status {
        std::optional<float> chamber_temp; ///< chamber thermistor reading, uncorrected (Celsius)
        std::optional<float> chamber_temp_corrected; ///< chamber air temperature at the print area: the thermistor plus a share, set by the bed Z position, of the bed's rise over it (Celsius); what the controller regulates
        std::optional<float> outlet_temp; ///< heater outlet air temperature (Celsius)
        std::optional<float> ribs_temp; ///< heater ribs temperature (Celsius)
        std::array<uint16_t, htcontroller::modbus::fan_count> fan_rpm; ///< heater fan speed (RPM)
        std::array<uint8_t, htcontroller::modbus::fan_count> fan_pwm_applied; ///< heater fan duty actually applied (0-255)
        uint8_t heater_pwm; ///< heater duty actually applied (0-255)
        float heater_avg_power; ///< average heater power since the previous status read (0-1)
        uint16_t heater_peak_current_ma; ///< highest heater current since the previous status read
        uint16_t heater_avg_current_ma; ///< average heater current since the previous status read. At 24 V it gives the heater power.
        uint16_t fault_flags; ///< htcontroller::modbus::fault_* bits, 0 when healthy
        uint16_t node_state; ///< htcontroller::modbus::node_state_*
    };

    // These are called from whatever task that needs them.

    /// nullopt until the first successful status read, and again after one fails.
    /// The fields are read one by one, so a snapshot may mix two consecutive status reads.
    [[nodiscard]] std::optional<Status> get_status() const;
    /// htcontroller::modbus::fault_* bits of the last status read, 0 when healthy.
    /// A lost controller keeps its last bits.
    [[nodiscard]] uint16_t fault_flags() const { return faults.load(); }
    enum class HeaterFault : uint8_t {
        none,
        retrying, ///< a fault holds the heater for a while, then the controller retries it
        latched, ///< a fault holds the heater until the controller is reset
    };
    /// The heater fault class of the last status read, the worse one if both are set. A lost controller keeps its
    /// last state. The faults that clear by themselves are in fault_flags() only.
    [[nodiscard]] HeaterFault heater_fault() const;

    /// Chamber target temperature (Celsius), nullopt = heating off. Clamped to the
    /// controller's maximum (htcontroller::modbus::chamber_target_temp_max).
    void set_chamber_target_temperature(std::optional<float> celsius);
    /// Upper limit of the heater duty the controller may apply (0-255).
    void set_heater_pwm_max(uint8_t pwm);
    /// Heater fan duty. pwm_auto (the default) leaves the speed to the controller:
    /// full speed while heating, off otherwise. After the heating stops the
    /// controller keeps each fan at least at the duty it ran at until the heater
    /// has cooled; a lower value applies only then.
    void set_fan_pwm(size_t fan, PWM255OrAuto pwm);
    /// The duty last set by set_fan_pwm().
    [[nodiscard]] PWM255OrAuto fan_pwm(size_t fan) const;
    /// Current bed Z position (mm); with the bed temperature it corrects the controller's chamber thermistor.
    void set_bed_z_position(float mm);
    /// Bed target temperature (Celsius), nullopt = off.
    void set_bed_target_temperature(std::optional<float> celsius);
    /// Measured bed temperature (Celsius), nullopt = no reading; the controller corrects its chamber thermistor by it.
    void set_bed_temperature(std::optional<float> celsius);

    void set_otp(const OTP_v5 &);
    [[nodiscard]] OTP_v5 get_otp() const;

    /// Presence of the controller on the bus, as seen by the puppy task
    enum class Presence : uint8_t {
        absent, ///< not discovered by the puppy bootstrap
        running, ///< answering
        lost, ///< discovered, then stopped answering; the puppy task keeps retrying it
    };

    [[nodiscard]] Presence get_presence() const { return presence.load(); }
    /// True while the controller answers; the chamber backend, the GUI and the enclosure fan curve follow this
    [[nodiscard]] bool is_enabled() const { return get_presence() == Presence::running; }
    /// Found by the puppy bootstrap or answering again after a retry
    void mark_running() { presence.store(Presence::running); }

    // These are called from the puppy task.

    /// The controller stopped answering: drop the last status, keep retrying it
    void mark_lost();

    /// Read the status block to verify the controller answers at its Modbus address.
    /// @param retries how many times a failed request is repeated
    CommunicationStatus ping(PuppyModbus &, size_t retries = PuppyModbus::default_retries);

    /// Initial post-bootstrap scan: ping() and schedule a write of the current control values.
    CommunicationStatus initial_scan(PuppyModbus &);

    /// initial_scan() of a lost controller with a single request, so a silent one holds the bus for one timeout only
    CommunicationStatus retry_scan(PuppyModbus &);

    /// Periodic refresh from the puppy task, at most one Modbus access per call.
    CommunicationStatus refresh(PuppyModbus &);

private:
    using StatusRegs = htcontroller::modbus::Status;
    using ControlRegs = htcontroller::modbus::Control;

    /// Status is only informative for now, no need to poll it hard
    static constexpr uint32_t status_max_age_ms = 250;
    /// The Control file is rewritten at least this often so the controller sees a changing activity. It also
    /// paces the retries of a write the controller rejected.
    static constexpr uint32_t control_heartbeat_ms = 250;

    /// Serializes the puppy task's Modbus operations (ping/initial_scan vs refresh).
    mutable freertos::Mutex mutex;
    std::atomic<Presence> presence { Presence::absent };
    OTP_v5 otp = {};

    // --- Read-side state, published by refresh_input(), read lock-free by getters ---

    /// Register block with the read timestamp used for max_age; puppy task only.
    ModbusInputRegisterBlock<StatusRegs::address, StatusRegs> status;

    /// True only after all status fields below are published, false after a failed read.
    std::atomic<bool> status_valid { false };
    std::atomic<uint16_t> chamber_temp_dc { htcontroller::modbus::temperature_invalid };
    std::atomic<uint16_t> chamber_temp_corrected_dc { htcontroller::modbus::temperature_invalid };
    std::atomic<uint16_t> outlet_temp_dc { htcontroller::modbus::temperature_invalid };
    std::atomic<uint16_t> ribs_temp_dc { htcontroller::modbus::temperature_invalid };
    std::array<std::atomic<uint16_t>, htcontroller::modbus::fan_count> fan_rpm {};
    std::array<std::atomic<uint16_t>, htcontroller::modbus::fan_count> fan_pwm_applied {};
    std::atomic<uint16_t> heater_pwm { 0 };
    std::atomic<uint16_t> heater_avg_power_permille { 0 };
    std::atomic<uint16_t> heater_peak_current_ma { 0 };
    std::atomic<uint16_t> heater_avg_current_ma { 0 };
    std::atomic<uint16_t> faults { 0 };
    /// Bits kept set once seen, until xlBuddy restarts: a controller restarted from its bootloader runs its
    /// start-up test again and may report 0, which must not unblock the heater. Puppy task only.
    uint16_t sticky_faults { 0 };
    std::atomic<uint16_t> node_state { htcontroller::modbus::node_state_initializing };

    // --- Desired write-side state, set lock-free by setters, written by write_control() ---

    std::atomic<uint16_t> chamber_target_temp_dc { 0 };
    std::atomic<uint16_t> heater_pwm_max_desired { 0 };
    std::array<std::atomic<uint16_t>, htcontroller::modbus::fan_count> fan_pwm_desired { htcontroller::modbus::fan_pwm_auto, htcontroller::modbus::fan_pwm_auto };
    static_assert(htcontroller::modbus::fan_count == 2, "fan_pwm_desired initializer lists one fan_pwm_auto per fan");
    std::atomic<uint16_t> bed_z_position_mm { 0 };
    std::atomic<uint16_t> bed_target_temp_dc { 0 };
    std::atomic<uint16_t> bed_temp_dc { htcontroller::modbus::temperature_invalid };
    /// Something changed since the last successful write (or a write failed)
    std::atomic<bool> control_dirty { true };

    static_assert(std::atomic<bool>::is_always_lock_free);
    static_assert(std::atomic<uint16_t>::is_always_lock_free);
    static_assert(std::atomic<Presence>::is_always_lock_free);

    // Puppy task only
    uint16_t control_activity = 0;
    /// When the controller last answered a Control write, accepted or rejected
    uint32_t control_last_write_ms = 0;
    /// The controller rejected the last Control write. Logged once per episode.
    bool control_rejected = false;
    /// fault_link is hidden from a (re)scan until the status read after an accepted Control write. A controller
    /// whose dead-man cut during an outage reports the cut until our writes reach it again, and XX539 already told
    /// the user about the outage.
    bool link_hidden = false;
    /// A Control write was accepted while fault_link is hidden: the next status read is the last one hidden
    bool link_write_accepted = false;
    RefreshCycle<HtController> refresh_cycle;

    CommunicationStatus scan(PuppyModbus &, size_t retries);
    CommunicationStatus refresh_input(PuppyModbus &, uint32_t max_age, size_t retries = PuppyModbus::default_retries);

    // Refresh cycle steps, caller holds `mutex`
    CommunicationStatus refresh_status(PuppyModbus &);
    CommunicationStatus write_control(PuppyModbus &);

    /// Store a desired value, mark the control file dirty if it changed
    void set_desired(std::atomic<uint16_t> &target, uint16_t value);
};

extern HtController htcontroller;

} // namespace buddy::puppies
