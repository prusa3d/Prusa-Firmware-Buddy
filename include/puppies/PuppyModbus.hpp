#pragma once

#include "modbus.h"

#include <stdint.h>
#include <array>
#include <cstring>
#include <functional>
#include <type_traits>
#include <optional>
#include <limits>
#include <modbus/modbus.hpp>
#include <puppies/communication_status.hpp>

namespace buddy::puppies {

class ModbusDevice;

#define MODBUS_DISCRETE struct __attribute__((__packed__)) __attribute__((aligned(sizeof(bool))))
#define MODBUS_REGISTER struct __attribute__((__packed__)) __attribute__((aligned(sizeof(uint16_t))))

struct ModbusInputBase {
    uint32_t last_read_timestamp_ms = std::numeric_limits<uint32_t>::max();
};

struct ModbusOutputBase {
    bool dirty = false; // Whether the value needs write
};

/**
 * Description of input block data
 */
template <uint16_t ADDRESS, typename DATA_T>
struct ModbusDiscreteInputBlock : ModbusInputBase {
    static_assert(sizeof(DATA_T) < 2000 * sizeof(bool), "Max register read size as defined by Modbus 584-844");
    static_assert(std::is_standard_layout<DATA_T>(), "This only works with plain data");
    static_assert(sizeof(DATA_T) % sizeof(bool) == 0, "Registers need to cover data");

    union {
        DATA_T value {}; // Discrete register data block as application value
        bool registers[sizeof(DATA_T) / sizeof(bool)]; // Input register data block as Modbus registers
    };
};

/**
 * Description of register block data
 */
template <uint16_t ADDRESS, typename DATA_T>
struct ModbusRegisterBlock {
    static_assert(sizeof(DATA_T) < 125 * sizeof(uint16_t), "Max register read size as defined by Modbus 584-844");
    static_assert(std::is_standard_layout<DATA_T>(), "This only works with plain data");
    static_assert(sizeof(DATA_T) % sizeof(uint16_t) == 0, "Registers need to cover data");

    union {
        DATA_T value {}; // Register data block as application value
        uint16_t registers[sizeof(DATA_T) / sizeof(uint16_t)]; // Register data block as Modbus registers
    };
};

/**
 * Description of input register block data
 */
template <uint16_t ADDRESS, typename DATA_T>
struct ModbusInputRegisterBlock : ModbusRegisterBlock<ADDRESS, DATA_T>, ModbusInputBase {};

/**
 * Description of holding register block data
 */
template <uint16_t ADDRESS, typename DATA_T>
struct ModbusHoldingRegisterBlock : ModbusRegisterBlock<ADDRESS, DATA_T>, ModbusInputBase, ModbusOutputBase {};

/**
 * Description of coil data
 */
template <uint16_t ADDRESS>
struct ModbusCoil : ModbusOutputBase {
    bool value {};
};

struct ModbusValueReference {
    void *data;
    uint8_t unit;
    uint16_t address;
    uint16_t data_count;
    uint16_t data_processed { 0 };
};

struct RequestTiming {
    uint32_t request_end_us; ///< Last byte of the request frame on the wire
    uint32_t response_end_us; ///< Response received (frame end + ~1 character of idle detection)
};

class PuppyModbus;

/// Round-robin refresh of a puppy: at most one Modbus access per run().
///
/// Each step performs one bus access and returns OK/ERROR, or SKIPPED when it has
/// nothing to do right now (cached data fresh enough, nothing dirty to write).
/// run() continues with the next step in the same call, returns the first OK/ERROR,
/// or SKIPPED once every step has been tried once without any of them touching the bus.
/// The puppy keeps the step table (typically `static constexpr`), this class only owns
/// the cursor so that consecutive calls continue where the previous one stopped.
template <typename Puppy>
class RefreshCycle {
public:
    using Step = CommunicationStatus (Puppy::*)(PuppyModbus &);

    template <size_t N>
    [[nodiscard]] CommunicationStatus run(Puppy &self, PuppyModbus &bus, const std::array<Step, N> &steps) {
        static_assert(N > 0);
        for (size_t tried = 0; tried < N; ++tried) {
            const Step step = steps[cursor % N];
            cursor = (cursor + 1) % N;

            const CommunicationStatus status = std::invoke(step, self, bus);
            if (status != CommunicationStatus::SKIPPED) {
                return status;
            }
        }
        return CommunicationStatus::SKIPPED;
    }

private:
    size_t cursor = 0;
};

[[deprecated("Puppy modbus should be accessed exclusively by puppy task, see BFW-8185")]] extern PuppyModbus puppyModbus;

class PuppyModbus : public modbus::ClientInterface {
    /**
     * This wraps liblightmodbus master and provides Modbus requests on top of PuppyBus interface.
     *
     * The idea is to have a copy of register data provided by
     *   ModbusDiscreteInputRegisterBlock, ModbusInputRegisterBlock, ModbusHoldingRegisterBlock and ModbusCoil
     * and use Communicate method to sync cached data with device registers.
     *
     * There is no locking mechanism to protect the communication chanell in place. All calls are
     * supposed to be performed from a single thread that pools all the subordinate devices.
     */
public:
    static constexpr auto MODBUS_RECEIVE_BUFFER_SIZE = 256; // 256 is maximum Modbus response size

    /**
     * @brief Share modbus buffer to other protocol on the same line.
     * Must be exclusive with ModBus: use it only under PuppyBus::LockGuard, as every Modbus request does.
     * @return buffer to be shared with other protocol
     */
    static std::array<uint8_t, MODBUS_RECEIVE_BUFFER_SIZE> &share_buffer();

    PuppyModbus();

    /// Repeats of a failed request
    static constexpr size_t default_retries = 3;

    /**
     * Synchronize input register with device
     */
    template <uint16_t ADDRESS, typename DATA_T>
    CommunicationStatus read(uint8_t unit, ModbusInputRegisterBlock<ADDRESS, DATA_T> &value, uint32_t max_age_ms = 0, RequestTiming *const timing = nullptr, size_t retries = default_retries) {
        return read_input(unit, value.registers, std::size(value.registers), ADDRESS, timing, value.last_read_timestamp_ms, max_age_ms, retries);
    }

    /**
     * Synchronize holding register with device
     *
     * This expects holding registers to be write only. Cached data are writtent to remote holding registers.
     */
    template <uint16_t ADDRESS, typename DATA_T>
    CommunicationStatus read(uint8_t unit, ModbusHoldingRegisterBlock<ADDRESS, DATA_T> &value, uint32_t max_age_ms = 0) {
        return read_holding(unit, value.registers, std::size(value.registers), ADDRESS, value.last_read_timestamp_ms, max_age_ms);
    }

    /**
     * Synchronize holding register with device
     *
     * This expects holding registers to be write only. Cached data are writtent to remote holding registers.
     */
    template <uint16_t ADDRESS, typename DATA_T>
    CommunicationStatus write(uint8_t unit, ModbusHoldingRegisterBlock<ADDRESS, DATA_T> &value) {
        return write_holding(unit, value.registers, std::size(value.registers), ADDRESS, value.dirty);
    }

    /**
     * Synchronize discrete input with device
     */
    template <uint16_t ADDRESS, typename DATA_T>
    CommunicationStatus read(uint8_t unit, ModbusDiscreteInputBlock<ADDRESS, DATA_T> &value, uint32_t max_age_ms = 0, size_t retries = default_retries) {
        return read_input(unit, value.registers, std::size(value.registers), ADDRESS, value.last_read_timestamp_ms, max_age_ms, retries);
    }

    /**
     * Synchronize coil with device
     */
    template <uint16_t ADDRESS>
    CommunicationStatus write(uint8_t unit, ModbusCoil<ADDRESS> &value) {
        return write_coil(unit, value.value, ADDRESS, value.dirty);
    }

    /**
     * Read FIFO queue
     */
    CommunicationStatus ReadFIFO(uint8_t unit, uint16_t address, std::array<uint16_t, 31> &buffer, size_t &read, size_t retries = 1);

    /// Last request begin timestamp
    uint32_t last_request_begin_ns;

    /// Last request end timestamp
    uint32_t last_request_end_ns;

    /// The exception the puppy answered to the last request, MODBUS_EXCEP_NONE
    /// when it answered the data or did not answer at all.
    [[nodiscard]] ModbusExceptionCode last_exception() const { return last_exception_code; }

    /// True when the puppy answered the last request with an exception that says
    /// it received the request and refused it (illegal function, address or
    /// value): the puppy is alive. A timeout or a broken frame says nothing about
    /// whether the puppy is there at all.
    [[nodiscard]] bool last_request_rejected() const;

    class ErrorLogSupressor {
    public:
        [[nodiscard]] ErrorLogSupressor();
        ~ErrorLogSupressor();
    };

    // timeout for complete communication turnaround until last byte is received
    static constexpr auto MODBUS_READ_TIMEOUT_MS = 30;

private:
    static constexpr uint16_t INVALID_REGISTER_VALUE = 0;

    ModbusMaster master;
    std::optional<ModbusValueReference> active_value;
    ModbusExceptionCode last_exception_code = MODBUS_EXCEP_NONE;
    std::array<uint8_t, MODBUS_RECEIVE_BUFFER_SIZE> response_buffer;

    [[nodiscard]] CommunicationStatus make_request(RequestTiming *const timing, size_t retries = default_retries);

    enum class SingleRequestResult {
        ok = 0,
        fail,
        retry,
        recover_and_retry,
    };
    [[nodiscard]] SingleRequestResult make_single_request(RequestTiming *const timing);

    static ModbusError static_data_callback(const ModbusMaster *master, const ModbusDataCallbackArgs *args);
    static ModbusError static_exception_callback(
        const ModbusMaster *master,
        uint8_t address,
        uint8_t function,
        ModbusExceptionCode code);
    ModbusError data_callback(const ModbusDataCallbackArgs *args);
    CommunicationStatus read_input(uint8_t unit, uint16_t *data, uint16_t count, uint16_t address, RequestTiming *const timing, uint32_t &timestamp_ms, uint32_t max_age_ms, size_t retries);

public:
    CommunicationStatus read_holding(uint8_t unit, uint16_t *data, uint16_t count, uint16_t address, uint32_t &timestamp_ms, uint32_t max_age_ms);
    CommunicationStatus write_holding(uint8_t unit, const uint16_t *data, uint16_t count, uint16_t address, bool &dirty);

private:
    CommunicationStatus read_input(uint8_t unit, bool *data, uint16_t count, uint16_t address, uint32_t &timestamp_ms, uint32_t max_age_ms, size_t retries);
    CommunicationStatus write_coil(uint8_t unit, bool value, uint16_t address, bool &dirty);

    [[nodiscard]] bool read_input_registers_impl(modbus::ServerAddress server_address, uint16_t address, std::span<uint16_t> registers) final;
    [[nodiscard]] bool write_holding_registers_impl(modbus::ServerAddress server_address, uint16_t address, std::span<const uint16_t> registers) final;
};

class ModbusDevice {
public:
    [[deprecated("Do not use this in new code")]] ModbusDevice(uint8_t unit);

    inline bool is_enabled() const {
        return enabled;
    }

    inline void set_enabled(bool enabled) {
        this->enabled = enabled;
    }

protected:
    uint8_t unit;
    bool enabled; //< When true, this puppy is connected and enabled
};

} // namespace buddy::puppies
