#include <puppies/htcontroller.hpp>

#include <common/timing.h>

#include <algorithm>
#include <cmath>
#include <modbus/server_address.hpp>
#include <mutex>
#include <utility>

namespace buddy::puppies {

namespace {
    using Lock = std::unique_lock<freertos::Mutex>;

    constexpr uint8_t unit = std::to_underlying(modbus::ServerAddress::htcontroller);

    /// Celsius -> decidegree register value; nullopt (or anything below zero) -> 0 = off.
    uint16_t to_decidegree(std::optional<float> celsius) {
        if (!celsius.has_value() || std::isnan(*celsius) || *celsius <= 0.0f) {
            // In to_decidegree is used to convert value in control direction, where 0 = off.
            return 0;
        }
        return static_cast<uint16_t>(std::clamp(std::lround(*celsius * 10.0f), 0L, static_cast<long>(htcontroller::modbus::temperature_invalid - 1)));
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
        .outlet_temp = from_decidegree(outlet_temp_dc.load()),
        .ribs_temp = from_decidegree(ribs_temp_dc.load()),
        .fan_rpm = {},
        .heater_pwm = static_cast<uint8_t>(std::min<uint16_t>(heater_pwm.load(), 255)),
        .heater_avg_power = std::min<uint16_t>(heater_avg_power_permille.load(), 1000) / 1000.0f,
        .heater_peak_current_ma = heater_peak_current_ma.load(),
        .fault_flags = fault_flags.load(),
        .node_state = node_state.load(),
    };
    for (size_t i = 0; i < result.fan_rpm.size(); ++i) {
        result.fan_rpm[i] = fan_rpm[i].load();
    }
    return result;
}

void HtController::set_desired(std::atomic<uint16_t> &target, uint16_t value) {
    if (target.exchange(value) != value) {
        control_dirty.store(true);
    }
}

void HtController::set_chamber_target_temperature(std::optional<float> celsius) {
    set_desired(chamber_target_temp_dc, std::min(to_decidegree(celsius), htcontroller::modbus::chamber_target_temp_max));
}

void HtController::set_heater_pwm_max(uint8_t pwm) {
    set_desired(heater_pwm_max_desired, pwm);
}

void HtController::set_fan_pwm(size_t fan, std::optional<uint8_t> pwm) {
    if (fan >= fan_pwm_desired.size()) {
        return;
    }
    set_desired(fan_pwm_desired[fan], pwm.value_or(htcontroller::modbus::fan_pwm_auto));
}

void HtController::set_bed_z_position(float mm) {
    const long rounded = std::isnan(mm) ? 0L : std::lround(mm);
    set_desired(bed_z_position_mm, static_cast<uint16_t>(std::clamp(rounded, 0L, 0xFFFFL)));
}

void HtController::set_bed_target_temperature(std::optional<float> celsius) {
    set_desired(bed_target_temp_dc, to_decidegree(celsius));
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

CommunicationStatus HtController::ping(PuppyModbus &bus) {
    Lock lock(mutex);
    return refresh_input(bus, 0);
}

CommunicationStatus HtController::initial_scan(PuppyModbus &bus) {
    const auto result = ping(bus);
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

CommunicationStatus HtController::refresh_input(PuppyModbus &bus, uint32_t max_age) {
    // Caller holds `mutex`
    const auto result = bus.read(unit, status, max_age);
    switch (result) {
    case CommunicationStatus::OK: {
        const StatusRegs &regs = status.value;
        chamber_temp_dc.store(regs.chamber_temp_dc);
        outlet_temp_dc.store(regs.outlet_temp_dc);
        ribs_temp_dc.store(regs.ribs_temp_dc);
        for (size_t i = 0; i < fan_rpm.size(); ++i) {
            fan_rpm[i].store(regs.fan_rpm[i]);
        }
        heater_pwm.store(regs.heater_pwm);
        heater_avg_power_permille.store(regs.heater_avg_power);
        heater_peak_current_ma.store(regs.heater_peak_current);
        fault_flags.store(regs.fault_flags);
        node_state.store(regs.node_state);
        status_valid.store(true);
        break;
    }
    case CommunicationStatus::ERROR:
        status_valid.store(false);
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
    block.value.activity = ++control_activity;
    block.dirty = true;

    const auto result = bus.write(unit, block);
    if (result == CommunicationStatus::OK) {
        control_last_write_ms = now;
    } else {
        // Try again next cycle, even if only the heartbeat was due
        control_dirty.store(true);
    }
    return result;
}

HtController htcontroller;

} // namespace buddy::puppies
