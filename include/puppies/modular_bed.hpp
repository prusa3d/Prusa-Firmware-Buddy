#pragma once

#include "puppies/PuppyModbus.hpp"
#include <freertos/mutex.hpp>
#include "module/modular_heatbed.h"
#include <modular_bed_errors.hpp>
#include <modular_bed_registers.hpp>
#include <option/has_puppy_modularbed.h>
#include <utility_extensions.hpp>
#include <array>
#include <atomic>
#include <optional>

static_assert(HAS_PUPPY_MODULARBED());

namespace buddy::puppies {

constexpr size_t bedlet_idx_to_board_number(size_t idx) {
    return idx + 1;
}

class ModularBed : public AdvancedModularBed {
public:
    static constexpr auto BEDLET_PERIOD_MS = 300;
    static constexpr auto BEDLET_MAX_X = X_HBL_COUNT;
    static constexpr auto BEDLET_MAX_Y = Y_HBL_COUNT;
    static constexpr auto BEDLET_SW_COUNT = BEDLET_MAX_X * BEDLET_MAX_Y;

    /// Bedlet controller has 16 slots (even on iX - it's the same as on XL), we need to be checking all of them. (BFW-5109)
    static constexpr auto BEDLET_COUNT = 16;

    using SystemDiscreteInput = modular_bed_shared::registers::SystemDiscreteInput;
    using HBDiscreteInput = modular_bed_shared::registers::HBDiscreteInput;
    using SystemInputRegister = modular_bed_shared::registers::SystemInputRegister;
    using SystemCoil = modular_bed_shared::registers::SystemCoil;
    using HBInputRegister = modular_bed_shared::registers::HBInputRegister;
    using HBHoldingRegister = modular_bed_shared::registers::HBHoldingRegister;
    using SystemHoldingRegister = modular_bed_shared::registers::SystemHoldingRegister;
    using HBCoil = modular_bed_shared::registers::HBCoil;

    static constexpr uint16_t GENERAL_DISCRETE_INPUTS_ADDR { std::to_underlying(SystemDiscreteInput::power_painc_status) };
    static constexpr uint16_t BEDLET_DISCRETE_INPUTS_ADDR { std::to_underlying(HBDiscreteInput::is_ready) };
    static constexpr uint16_t FAULT_STATUS_ADDR { std::to_underlying(SystemInputRegister::fault_status) };
    static constexpr uint16_t STATIC_INPUT_REGISTERS_ADDR { std::to_underlying(SystemInputRegister::hw_bom_id) };
    static constexpr uint16_t CURRENTS_ADDR { std::to_underlying(SystemInputRegister::adc_current_1) };
    static constexpr uint16_t CLEAR_FAULT_ADDR { std::to_underlying(SystemCoil::clear_fault_status) };
    static constexpr uint16_t RESET_OVECURRENT_FAULT_ADDR { std::to_underlying(SystemCoil::reset_overcurrent_fault) };
    static constexpr uint16_t TEST_HEATING_ADDR { std::to_underlying(SystemCoil::test_hb_heating) };
    static constexpr uint16_t PRINT_FAN_ACTIVE_ADDR { std::to_underlying(SystemCoil::print_fan_active) };
    static constexpr uint16_t ENABLE_BEDLET_CONNECTED_CHECK_ADDR { std::to_underlying(SystemCoil::enable_bedlet_connected_check) };
    static constexpr uint16_t CHAMBER_TEMPERATURE_ADDR { std::to_underlying(SystemHoldingRegister::chamber_temperature) };
    static constexpr uint16_t BEDLET_INPUT_REGISTERS_ADDR { std::to_underlying(HBInputRegister::fault_status) };
    static constexpr uint16_t BEDLET_TARGET_TEMP_ADDR { std::to_underlying(HBHoldingRegister::target_temperature) };
    static constexpr uint16_t BEDLET_MEASURED_MAX_CURRENT_ADDR { std::to_underlying(HBHoldingRegister::measured_max_current) };
    static constexpr uint16_t BEDLET_CLEAR_FAULT_ADDR { std::to_underlying(HBCoil::clear_fault_status) };
    static constexpr uint16_t MCU_TEMPERATURE_ADDR { std::to_underlying(SystemInputRegister::mcu_temperature) };

    using SystemError = modular_bed_shared::errors::SystemError;
    using HeatbedletError = modular_bed_shared::errors::HeatbedletError;

    ModularBed(uint8_t modbus_address);
    ModularBed(const ModularBed &) = delete;

    /// @param retries how many times a failed request is repeated
    CommunicationStatus ping(PuppyModbus &, size_t retries = PuppyModbus::default_retries);
    CommunicationStatus initial_scan(PuppyModbus &);

    /**
     * @brief Refresh bed state.
     * @return CommunicationStatus::OK on success
     */
    CommunicationStatus refresh(PuppyModbus &);

    void clear_fault();

    // Smart bed API (allows separate control of bedlets)
    void set_target(const uint8_t column, const uint8_t row, float target_temp) override;
    float get_target(const uint8_t column, const uint8_t row) override;
    float get_temp(const uint8_t column, const uint8_t row) override;

    // Convert x,y to index
    uint16_t idx(const uint8_t column, const uint8_t row);

    // Set non-enabled bedlet temperatures so warping of the bed is avoided
    void update_bedlet_temps(uint16_t enabled_mask, float target_temp) override;

    // notify modular bed about activity of print fan (to relax temperature checks)
    void set_print_fan_active(bool active);

    /// Airflow of the chamber heater fans over the bed. Relaxes the temperature checks like the print fan does.
    void set_chamber_airflow_active(bool active);

    /// Chamber air temperature for the bedlet regulators and checks. nullopt is an unknown temperature: the bed
    /// uses its default, which does not relax the bedlet peak check.
    /// The register is written only when the rounded value changes, so this may be called every cycle.
    void set_chamber_temperature(std::optional<float> celsius);

    // enable/disable BedletConnected error checking (for heater selftest)
    void set_enable_bedlet_connected_check(bool enable);

    // Combined heater current [A]
    float get_heater_current();

    uint16_t get_mcu_temperature();

    void safe_state();

private:
    MODBUS_DISCRETE GeneralStatus {
        bool power_panic_status {};
        bool current_fault_status {};
    };

    MODBUS_REGISTER GeneralStatic {
        uint16_t hw_bom_id {};
        uint32_t hw_otp_timestamp {};
        uint16_t hw_data_matrix[12] {};
        uint16_t heatbedlet_count {};
    };

    MODBUS_REGISTER BedletData {
        HeatbedletError fault_status[BEDLET_COUNT] {};
        uint16_t measured_temperature[BEDLET_COUNT] {};
        uint16_t pwm_state[BEDLET_COUNT] {};
        uint16_t p_value[BEDLET_COUNT] {};
        uint16_t i_value[BEDLET_COUNT] {};
        uint16_t d_value[BEDLET_COUNT] {};
        uint16_t tc_value[BEDLET_COUNT] {};
    };

    MODBUS_REGISTER CurrentsData {
        int16_t A_measured {};
        int16_t B_measured {};
        int16_t A_expected {};
        int16_t B_expected {};
    };

    ModbusDiscreteInputBlock<GENERAL_DISCRETE_INPUTS_ADDR, GeneralStatus> general_status {};
    ModbusInputRegisterBlock<STATIC_INPUT_REGISTERS_ADDR, GeneralStatic> general_static {};
    ModbusHoldingRegisterBlock<BEDLET_MEASURED_MAX_CURRENT_ADDR, uint16_t[BEDLET_COUNT]> bedlet_measured_max_current {};
    ModbusDiscreteInputBlock<BEDLET_DISCRETE_INPUTS_ADDR, bool> general_ready {};
    ModbusInputRegisterBlock<FAULT_STATUS_ADDR, SystemError> general_fault {};
    ModbusCoil<CLEAR_FAULT_ADDR> clear_fault_status {};
    ModbusCoil<RESET_OVECURRENT_FAULT_ADDR> reset_overcurrent {};
    ModbusCoil<TEST_HEATING_ADDR> test_heating {};
    ModbusCoil<PRINT_FAN_ACTIVE_ADDR> print_fan_active {};
    ModbusCoil<ENABLE_BEDLET_CONNECTED_CHECK_ADDR> enable_bedlet_connected_check {};
    ModbusHoldingRegisterBlock<CHAMBER_TEMPERATURE_ADDR, uint16_t> chamber_temperature {};
    /// Set lock-free by set_chamber_temperature(), copied into chamber_temperature by the puppy task
    std::atomic<uint16_t> chamber_temperature_desired;

protected:
    struct cost_and_enable_mask_t {
        uint8_t cost;
        uint16_t enable_mask;
    };

    struct side_t {
        uint8_t dim;
        int8_t sign;
    };

    // update gradients of enabled bedlets so that temperature is not too different between neighboring bedlets
    void update_gradients(uint16_t enabled_mask);
    // calculate cost and bedlets to enable, when we want to to enable bedlets towards one specific side
    cost_and_enable_mask_t touch_side(uint16_t enabled_mask, side_t side);

    // calculate what betlets to enable so that betlets towards two sides are heated
    uint16_t expand_to_sides(uint16_t enabled_mask, float target_temp);

private:
    /// Address of the puppy on the modbus
    const uint8_t unit;

    // Read-side state — populated under mutex by puppy task, read lock-free by Marlin.
    std::array<std::atomic<uint16_t>, BEDLET_COUNT> bedlet_temp {};
    std::atomic<int16_t> heater_current_a { 0 };
    std::atomic<int16_t> heater_current_b { 0 };
    std::atomic<uint16_t> mcu_temperature { 0 };

    static_assert(std::atomic<int16_t>::is_always_lock_free);
    static_assert(std::atomic<uint16_t>::is_always_lock_free);
    static_assert(std::atomic<bool>::is_always_lock_free);

    // Timestamps for skip-if-fresh logic (puppy task only).
    uint32_t bedlet_data_last_read_ms { 0 };
    uint32_t currents_last_read_ms { 0 };
    uint32_t mcu_temperature_last_read_ms { 0 };
    bool bedlet_target_temp_dirty { false };

    // The two inputs of the print_fan_active coil. print_fan_on is protected by mutex, chamber_airflow_on is set
    // lock-free and taken over by the puppy task.
    bool print_fan_on { false };
    std::atomic<bool> chamber_airflow_on { false };

    // Target temperatures for all bedlets, protected by mutex.
    std::array<uint16_t, BEDLET_COUNT> bedlet_target_temps {};

    freertos::Mutex mutex;
    static constexpr uint32_t MAX_UNREAD_MS = 1000;

    void set_target(const uint8_t idx, float target_temp);
    float get_temp(const uint16_t idx);
    float get_target(const uint8_t idx);
    void update_print_fan_active_nolock();

    CommunicationStatus write_clear_fault_status(PuppyModbus &);
    CommunicationStatus write_reset_overcurrent(PuppyModbus &);
    CommunicationStatus write_test_heating(PuppyModbus &);
    CommunicationStatus write_print_fan_active(PuppyModbus &);
    CommunicationStatus write_enable_bedlet_connected_check(PuppyModbus &);
    CommunicationStatus write_chamber_temperature(PuppyModbus &);
    CommunicationStatus read_general_status(PuppyModbus &);
    CommunicationStatus read_general_ready(PuppyModbus &);
    CommunicationStatus read_currents(PuppyModbus &);
    CommunicationStatus read_bedlet_data(PuppyModbus &);
    CommunicationStatus read_general_fault(PuppyModbus &);
    CommunicationStatus write_bedlet_target_temp(PuppyModbus &);
    CommunicationStatus read_bedlet_measured_max_current(PuppyModbus &);
    CommunicationStatus read_mcu_temperature(PuppyModbus &);
};

extern ModularBed modular_bed;

} // namespace buddy::puppies
