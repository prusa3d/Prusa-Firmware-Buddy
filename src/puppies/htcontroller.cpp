#include <puppies/htcontroller.hpp>

#include <common/timing.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <logging/log.hpp>
#include <modbus/server_address.hpp>
#include <mutex>
#include <utility>

LOG_COMPONENT_REF(Puppies);

namespace buddy::puppies {

namespace {
    /// Gates the warning about a failed Status read to the first failure of a run; puppy task only
    bool last_read_ok = true;
    /// Fault flags of the last good Status read, for the logs of a fault edge; puppy task only
    uint16_t last_fault_flags = 0;

#if LOG_LOWEST_SEVERITY <= 1
    // Trace of the HT controller exchange, puppy task only
    constexpr uint32_t debug_log_period_ms = 1000;
    uint32_t debug_last_status_log_ms = 0;
    uint32_t debug_last_control_log_ms = 0;
    htcontroller::modbus::Control debug_last_control {};

    /// Fan register in the control trace: the duty, or "auto" for the sentinel that leaves the fan to the controller
    struct FanPwmText {
        explicit FanPwmText(uint16_t wire) {
            if (wire == htcontroller::modbus::fan_pwm_auto) {
                std::strcpy(text.data(), "auto");
            } else {
                snprintf(text.data(), text.size(), "%u", wire);
            }
        }
        const char *c_str() const { return text.data(); }
        std::array<char, 6> text {};
    };
#endif

    using Lock = std::unique_lock<freertos::Mutex>;

    constexpr uint8_t unit = std::to_underlying(modbus::ServerAddress::htcontroller);

    /// Celsius -> decidegree register value, rounded and clamped to the register's valid range.
    uint16_t round_to_decidegree(float celsius) {
        return static_cast<uint16_t>(std::clamp(std::lround(celsius * 10.0f), 0L, static_cast<long>(htcontroller::modbus::temperature_invalid - 1)));
    }

    /// Celsius -> decidegree register value for a setting; nullopt, NaN or anything below zero -> 0 = off.
    uint16_t to_decidegree(std::optional<float> celsius) {
        if (!celsius.has_value() || std::isnan(*celsius) || *celsius <= 0.0f) {
            return 0;
        }
        return round_to_decidegree(*celsius);
    }

    /// Celsius -> decidegree register value for a measurement; nullopt or NaN -> temperature_invalid.
    uint16_t to_decidegree_or_invalid(std::optional<float> celsius) {
        if (!celsius.has_value() || std::isnan(*celsius)) {
            return htcontroller::modbus::temperature_invalid;
        }
        return round_to_decidegree(*celsius);
    }

    /// Decidegree -> Celsius register; 0xFFFF = invalid, otherwise divide by 10.0f.
    std::optional<float> from_decidegree(uint16_t value) {
        if (value == htcontroller::modbus::temperature_invalid) {
            return std::nullopt;
        }
        return value / 10.0f;
    }
} // namespace

// --- Any task ---

std::optional<HtController::Status> HtController::get_status() const {
    if (!status_valid.load()) {
        return std::nullopt;
    }
    Status result {
        .chamber_temp = from_decidegree(chamber_temp_dc.load()),
        .chamber_temp_corrected = from_decidegree(chamber_temp_corrected_dc.load()),
        .outlet_temp = from_decidegree(outlet_temp_dc.load()),
        .ribs_temp = from_decidegree(ribs_temp_dc.load()),
        .fan_rpm = {},
        .fan_pwm_applied = {},
        .heater_pwm = static_cast<uint8_t>(std::min<uint16_t>(heater_pwm.load(), 255)),
        .heater_avg_power = std::min<uint16_t>(heater_avg_power_permille.load(), 1000) / 1000.0f,
        .heater_peak_current_ma = heater_peak_current_ma.load(),
        .heater_avg_current_ma = heater_avg_current_ma.load(),
        .fault_flags = faults.load(),
        .node_state = node_state.load(),
    };
    for (size_t i = 0; i < result.fan_rpm.size(); ++i) {
        result.fan_rpm[i] = fan_rpm[i].load();
        result.fan_pwm_applied[i] = static_cast<uint8_t>(std::min<uint16_t>(fan_pwm_applied[i].load(), 255));
    }
    return result;
}

// Every setter clamps its Control field to the register's range. The controller rejects a Control write with any
// value out of range and stores nothing, and its dead-man then stops the heater.
void HtController::set_desired(std::atomic<uint16_t> &target, uint16_t value) {
    if (target.exchange(value) != value) {
        control_dirty.store(true);
    }
}

HtController::HeaterFault HtController::heater_fault() const {
    const uint16_t f = faults.load();
    if (f & htcontroller::modbus::fault_latched_mask) {
        return HeaterFault::latched;
    }
    if (f & htcontroller::modbus::fault_retry_mask) {
        return HeaterFault::retrying;
    }
    return HeaterFault::none;
}

void HtController::set_chamber_target_temperature(std::optional<float> celsius) {
    set_desired(chamber_target_temp_dc, std::min(to_decidegree(celsius), htcontroller::modbus::chamber_target_temp_max));
}

void HtController::set_heater_pwm_max(uint8_t pwm) {
    set_desired(heater_pwm_max_desired, pwm);
}

void HtController::set_fan_pwm(size_t fan, PWM255OrAuto pwm) {
    if (fan >= fan_pwm_desired.size()) {
        return;
    }
    const uint16_t wire = pwm.has_value() ? pwm->value : htcontroller::modbus::fan_pwm_auto;
    set_desired(fan_pwm_desired[fan], wire);
}

PWM255OrAuto HtController::fan_pwm(size_t fan) const {
    if (fan >= fan_pwm_desired.size()) {
        return pwm_auto;
    }
    const uint16_t wire = fan_pwm_desired[fan].load();
    if (wire == htcontroller::modbus::fan_pwm_auto) {
        return pwm_auto;
    }
    return PWM255(static_cast<PWM255::Value>(wire));
}

void HtController::set_bed_z_position(float mm) {
    const long rounded = std::isnan(mm) ? 0L : std::lround(mm);
    set_desired(bed_z_position_mm, static_cast<uint16_t>(std::clamp(rounded, 0L, 0xFFFFL)));
}

void HtController::set_bed_target_temperature(std::optional<float> celsius) {
    set_desired(bed_target_temp_dc, to_decidegree(celsius));
}

void HtController::set_bed_temperature(std::optional<float> celsius) {
    set_desired(bed_temp_dc, to_decidegree_or_invalid(celsius));
}

void HtController::set_otp(const OTP_v5 &v) {
    Lock lock(mutex);
    otp = v;
}

OTP_v5 HtController::get_otp() const {
    Lock lock(mutex);
    return otp;
}

// --- Puppy task ---

void HtController::mark_lost() {
    presence.store(Presence::lost);
    status_valid.store(false);
}

CommunicationStatus HtController::ping(PuppyModbus &bus, size_t retries) {
    Lock lock(mutex);
    return refresh_input(bus, 0, retries);
}

CommunicationStatus HtController::initial_scan(PuppyModbus &bus) {
    return scan(bus, PuppyModbus::default_retries);
}

CommunicationStatus HtController::retry_scan(PuppyModbus &bus) {
    return scan(bus, 0);
}

CommunicationStatus HtController::scan(PuppyModbus &bus, size_t retries) {
    CommunicationStatus result;
    {
        Lock lock(mutex);
        link_hidden = true;
        link_write_accepted = false;
        result = refresh_input(bus, 0, retries);
    }
    // The controller may have just (re)started with default values, push ours
    // in the first refresh cycle regardless of what we think it has.
    control_dirty.store(true);
    return result;
}

CommunicationStatus HtController::refresh(PuppyModbus &bus) {
    Lock lock(mutex);
    static constexpr auto steps = std::to_array<RefreshCycle<HtController>::Step>({
        &HtController::refresh_status,
        &HtController::write_control,
    });
    return refresh_cycle.run(*this, bus, steps);
}

CommunicationStatus HtController::refresh_status(PuppyModbus &bus) {
    return refresh_input(bus, status_max_age_ms);
}

CommunicationStatus HtController::refresh_input(PuppyModbus &bus, uint32_t max_age, size_t retries) {
    // Caller holds `mutex`
    const auto result = bus.read(unit, status, max_age, nullptr, retries);
    switch (result) {
    case CommunicationStatus::OK: {
        const StatusRegs &regs = status.value;
        chamber_temp_dc.store(regs.chamber_temp_dc);
        chamber_temp_corrected_dc.store(regs.chamber_temp_corrected_dc);
        outlet_temp_dc.store(regs.outlet_temp_dc);
        ribs_temp_dc.store(regs.ribs_temp_dc);
        for (size_t i = 0; i < fan_rpm.size(); ++i) {
            fan_rpm[i].store(regs.fan_rpm[i]);
            fan_pwm_applied[i].store(regs.fan_pwm[i]);
        }
        heater_pwm.store(regs.heater_pwm);
        heater_avg_power_permille.store(regs.heater_avg_power);
        heater_peak_current_ma.store(regs.heater_peak_current);
        heater_avg_current_ma.store(regs.heater_avg_current);
        namespace mb = htcontroller::modbus;
        const uint16_t kept = regs.fault_flags & mb::fault_kept_by_master_mask;
        if (kept & ~sticky_faults) {
            log_error(Puppies, "HTC fault 0x%04x kept until restart: chamber heating stays off", kept);
        }
        sticky_faults |= kept;
        const uint16_t f = regs.fault_flags | sticky_faults;
        uint16_t flags = f;
        if (link_hidden) {
            flags &= ~mb::fault_link;
            link_hidden = !link_write_accepted;
        }
        faults.store(flags);
        node_state.store(regs.node_state);
        status_valid.store(true);

        if ((f ^ last_fault_flags) & mb::fault_outlet_hot) {
            if (f & mb::fault_outlet_hot) {
                log_warning(Puppies, "HTC outlet air above limit at %u ddegC", regs.outlet_temp_dc);
            } else {
                log_info(Puppies, "HTC outlet air below release at %u ddegC", regs.outlet_temp_dc);
            }
        }
#if LOG_LOWEST_SEVERITY <= 1
        const uint32_t now = ticks_ms();
        const bool faults_changed = f != last_fault_flags;
        if (faults_changed || !last_read_ok || now - debug_last_status_log_ms >= debug_log_period_ms) {
            debug_last_status_log_ms = now;
            // Two lines: one would exceed the log message length and lose the heater fields
            log_debug(Puppies, "HTC status: state %u up %us faults 0x%04x%s%s%s%s%s%s%s%s%s%s%s%s%s%s chamber %u (sensor %u) outlet %u ribs %u ddegC",
                regs.node_state, regs.uptime_s, f,
                (f & mb::fault_overtemp) ? " OVERTEMP" : "", (f & mb::fault_sensor) ? " SENSOR" : "", (f & mb::fault_link) ? " LINK" : "",
                (f & mb::fault_hw_overcurrent) ? " HW_OC" : "", (f & mb::fault_fw_overcurrent) ? " FW_OC" : "", (f & mb::fault_hw_latch_active) ? " LATCH_NOW" : "",
                (f & mb::fault_outlet_hot) ? " OUTLET_HOT" : "", (f & mb::fault_sensors_swapped) ? " SWAPPED" : "",
                (f & mb::fault_no_load) ? " NO_LOAD" : "", (f & mb::fault_heater_stuck) ? " STUCK" : "", (f & mb::fault_no_rise) ? " NO_RISE" : "", (f & mb::fault_fan) ? " FAN" : "",
                (f & mb::fault_reference) ? " REFERENCE" : "", (f & mb::fault_self_test) ? " SELF_TEST" : "",
                regs.chamber_temp_corrected_dc, regs.chamber_temp_dc, regs.outlet_temp_dc, regs.ribs_temp_dc);
            log_debug(Puppies, "HTC outputs: fans rpm %u/%u pwm %u/%u, heater pwm %u avg %u permille, current avg %u peak %u mA",
                regs.fan_rpm[0], regs.fan_rpm[1], regs.fan_pwm[0], regs.fan_pwm[1], regs.heater_pwm, regs.heater_avg_power, regs.heater_avg_current, regs.heater_peak_current);
        }
#endif
        last_fault_flags = f;
        last_read_ok = true;
        break;
    }
    case CommunicationStatus::ERROR:
        status_valid.store(false);
        if (last_read_ok) {
            log_warning(Puppies, "HTC status read failed");
        }
        last_read_ok = false;
        break;
    case CommunicationStatus::SKIPPED:
        break;
    }
    return result;
}

CommunicationStatus HtController::write_control(PuppyModbus &bus) {
    // Caller holds `mutex`
    const uint32_t now = ticks_ms();
    const bool heartbeat_due = (now - control_last_write_ms) >= control_heartbeat_ms;
    // Clear dirty before snapshotting; a racing setter then either lands in
    // our snapshot or re-marks dirty for the next cycle.
    const bool was_dirty = control_dirty.exchange(false);
    if (!was_dirty && !heartbeat_due) {
        return CommunicationStatus::SKIPPED;
    }

    ModbusHoldingRegisterBlock<ControlRegs::address, ControlRegs> block {};
    block.value.chamber_target_temp = chamber_target_temp_dc.load();
    block.value.heater_pwm_max = heater_pwm_max_desired.load();
    for (size_t i = 0; i < fan_pwm_desired.size(); ++i) {
        block.value.fan_pwm[i] = fan_pwm_desired[i].load();
    }
    block.value.bed_z_position = bed_z_position_mm.load();
    block.value.bed_target_temp = bed_target_temp_dc.load();
    block.value.bed_temp = bed_temp_dc.load();
    block.value.activity = ++control_activity;
    block.dirty = true;

    // The first rejected write logs on both sides, the retries of the same values stay quiet
    std::optional<PuppyModbus::ErrorLogSupressor> quiet;
    if (control_rejected) {
        quiet.emplace();
    }
    const auto result = bus.write(unit, block);
    quiet.reset();
    const bool rejected = result == CommunicationStatus::ERROR && bus.last_request_rejected();

#if LOG_LOWEST_SEVERITY <= 1
    const ControlRegs &c = block.value;
    const bool changed = c.chamber_target_temp != debug_last_control.chamber_target_temp || c.heater_pwm_max != debug_last_control.heater_pwm_max
        || c.fan_pwm != debug_last_control.fan_pwm || c.bed_target_temp != debug_last_control.bed_target_temp;
    if (changed || (result != CommunicationStatus::OK && !control_rejected) || now - debug_last_control_log_ms >= debug_log_period_ms) {
        debug_last_control_log_ms = now;
        debug_last_control = c;
        log_debug(Puppies, "HTC control: target %u ddegC pwm_max %u fans %s/%s bed %u (target %u) ddegC z %u mm activity %u -> %s",
            c.chamber_target_temp, c.heater_pwm_max, FanPwmText(c.fan_pwm[0]).c_str(), FanPwmText(c.fan_pwm[1]).c_str(), c.bed_temp, c.bed_target_temp, c.bed_z_position, c.activity,
            result == CommunicationStatus::OK ? "ok" : (rejected ? "REJECTED" : "FAILED"));
    }
#endif

    if (rejected) {
        // The controller answers, it refuses the values: a bug on this side, not a lost controller. The
        // controller stores nothing. After an accepted write its dead-man cuts the heater and reports fault_link
        // until a write gets through. Before the first one it holds no target and reports nothing. The heartbeat
        // keeps offering the values, a setter change sends them at once.
        if (!control_rejected) {
            log_error(Puppies, "HTC Control rejected by the controller (Modbus exception %u): a value out of range or a register map mismatch", static_cast<unsigned>(bus.last_exception()));
        }
        control_rejected = true;
        control_last_write_ms = now;
        return CommunicationStatus::OK;
    }
    control_rejected = false;

    if (result == CommunicationStatus::OK) {
        control_last_write_ms = now;
        link_write_accepted = link_hidden;
    } else {
        // Try again next cycle, even if only the heartbeat was due
        control_dirty.store(true);
    }
    return result;
}

HtController htcontroller;

} // namespace buddy::puppies
