#pragma once

/**
 * Provide communication base classes for TI DRVxxxx drivers
 *
 * The library misses tighter coupling to the buddy firmware. What is missing:
 * - mutual exclusion for the drivers (though, the way it is done in TMCStepper
 *   is not ideal IMHO)
 * - should we even rely on the Arduino compatibility layer?
 */

#include "drv_spi.hpp"
#include <Arduino.h>
#include <cstdlib>
#include <cstring>
#include <timing.h>

// Locking primitives
extern "C" void drv_serial_lock_init();
extern "C" bool drv_serial_lock_acquire();
extern "C" void drv_serial_lock_release();
extern "C" void drv_communication_error();

namespace driver::tistepper::detail {

enum class RegisterMode : uint8_t {
    Read = 0b01,
    Write = 0b10,
    ReadWrite = 0b11
};

/**
 * Register connects a given memory layout with an address
 */
struct RegisterBase {
    using type = uint8_t;
    inline type &raw() { return *reinterpret_cast<type *>(this); }
    inline const type &raw() const { return *reinterpret_cast<const type *>(this); }

protected:
    // prevent this helper class to be instantiated directly
    RegisterBase() = default;
};

template <typename Layout, RegisterMode MODE, unsigned int ADDRESS>
struct Register : RegisterBase {
    Layout value;
    static_assert(sizeof(value) == sizeof(type));
    static constexpr unsigned int addr = ADDRESS;
    static constexpr RegisterMode mode = MODE;
};

enum class AddressType {
    TI_ADDRESS_5_BIT,
    TI_ADDRESS_6_BIT
};

template <AddressType TI_ADDRESS_TYPE>
class ArduinoSpiInterface {
    DrvSPI &_SPI; // SPI used for communication
    uint16_t _chipSelect; // nSCS pin
    sys_timestamp_t last_operation_ts; ///< time when last nSCS was deselected
    bool locked; // transaction lock state

    ///< required pause between nSCS frames
    static constexpr int32_t MINIMAL_PAUSE_BETWEEN_REQUESTS_NS = 500;

    /// The driver needs a small delay before an additional SPI transaction.
    /// This waits in case two adjacent requests were made too fast
    void ensure_pause() {
        sys_timestamp_t cur_ts = get_sys_timestamp();
        while (transaction_busy(cur_ts)) {
            cur_ts = get_sys_timestamp();
        }
    }

    class CommunicationLockGuard {
        ArduinoSpiInterface &asi;
        friend CommunicationLockGuard ArduinoSpiInterface::lock();

        CommunicationLockGuard(ArduinoSpiInterface &asi)
            : asi(asi) {
            if (!drv_serial_lock_acquire()) {
                abort();
            }
            assert(!asi.locked);
            asi.locked = true;
        }

    public:
        ~CommunicationLockGuard() {
            assert(asi.locked);
            asi.locked = false;
            drv_serial_lock_release();
        }
    };

    /**
     * @brief Return a guard for the exclusive SPI transaction lock
     * This guard ensures that no concurrent access can be performed on driver. This lock can be used to
     * perform atomic operation on the cached registers. This is usually followed by constructing a
     * ChipSelectGuard through cs().
     */
    [[nodiscard]] CommunicationLockGuard lock() {
        return CommunicationLockGuard(*this);
    }

    class ChipSelectGuard {
        ArduinoSpiInterface &asi;
        friend ChipSelectGuard ArduinoSpiInterface::cs();

        ChipSelectGuard(ArduinoSpiInterface &asi)
            : asi(asi) {
            asi.ensure_pause();
            assert(digitalRead(asi._chipSelect));
            digitalWrite(asi._chipSelect, false);
        }

    public:
        ~ChipSelectGuard() {
            assert(!digitalRead(asi._chipSelect));
            digitalWrite(asi._chipSelect, true);
            asi.transaction_mark_end();
        }
    };

    /**
     * @brief Return a guard to perform chipselect on the driver
     * This guard performs chipselect/deselect on the driver, while ensuring that the resulting SPI
     * transaction respects the minimun nSCS delay. This needs to be constructed before calling
     * readRegisterRaw/writeRegisterRaw, and in general requires the global driver lock to be
     * previously acquired through lock().
     */
    [[nodiscard]] ChipSelectGuard cs() {
        return ChipSelectGuard(*this);
    }

    uint8_t readRegisterRaw(uint8_t address) {
        uint16_t response;
        {
            ChipSelectGuard _ = cs();

            if constexpr (TI_ADDRESS_TYPE == AddressType::TI_ADDRESS_5_BIT) {
                response = _SPI.transfer16((0x20 | (uint16_t(address) & 0b11111)) << 9);
            } else if constexpr (TI_ADDRESS_TYPE == AddressType::TI_ADDRESS_6_BIT) {
                response = _SPI.transfer16((0x40 | (uint16_t(address) & 0b111111)) << 8);
            } else {
                []<bool flag = false>() { static_assert(flag, "Unsupported address length"); }
                ();
            }
        }

        // highest two bits should be 11, if not, there is something wrong with the driver or communication
        if ((response & 0xC000) != 0xC000) {
            drv_communication_error();
        }

        return response & 0xFF;
    };

    void writeRegisterRaw(uint8_t address, uint8_t value) {
        uint16_t response;
        {
            ChipSelectGuard _ = cs();

            if constexpr (TI_ADDRESS_TYPE == AddressType::TI_ADDRESS_5_BIT) {
                response = _SPI.transfer16(((uint16_t(address) & 0b11111) << 9) | value);
            } else if constexpr (TI_ADDRESS_TYPE == AddressType::TI_ADDRESS_6_BIT) {
                response = _SPI.transfer16(((uint16_t(address) & 0b111111) << 8) | value);
            } else {
                []<bool flag = false>() { static_assert(flag, "Unsupported address length"); }
                ();
            }
        }

        // highest two bits should be 11, if not, there is something wrong with the driver or communication
        if ((response & 0xC000) != 0xC000) {
            drv_communication_error();
        }
    }

public:
    ArduinoSpiInterface(DrvSPI &SPI, uint16_t chipSelect)
        : _SPI(SPI)
        , _chipSelect(chipSelect)
        , locked(false) {}

    void init() {
        digitalWrite(_chipSelect, true);
        transaction_mark_end();
    }

    /**
     * @brief Return true when the driver is busy and cannot accept an immediate new transaction
     * @param ts Requested system time for the new transaction
     * @warning Needs to be used while holding the serial lock
     **/
    bool transaction_busy(const sys_timestamp_t &ts) {
        static_assert(MINIMAL_PAUSE_BETWEEN_REQUESTS_NS < 1e9);
        return sys_timestamp_ns_diff(&ts, &last_operation_ts) < MINIMAL_PAUSE_BETWEEN_REQUESTS_NS;
    }

    /**
     * @brief Mark the end of the last serial transaction with the provided timestamp
     * @param ts System time at the end of the last transaction
     * @warning Needs to be used while holding the serial lock
     **/
    void transaction_mark_end(const sys_timestamp_t &ts) {
        last_operation_ts = ts;
    }

    /**
     * @brief Mark the current time as the end of the last serial transaction
     * @warning Needs to be used while holding the serial lock
     **/
    void transaction_mark_end() {
        transaction_mark_end(get_sys_timestamp());
    }

    /**
     * Checks if there is chip in the bus and the chip is responsive
     */
    bool isAlive() {
        uint16_t response;
        {
            CommunicationLockGuard _com_guard = lock();
            ChipSelectGuard _cs_guard = cs();
            response = _SPI.transfer16(0xAAAA);
        }

        // The first two bits are always high
        return (response >> 14) == 0b11;
    }

    /**
     * Perform a raw register read
     */
    uint8_t readRegister(uint8_t address) {
        CommunicationLockGuard _ = lock();
        return readRegisterRaw(address);
    };

    /**
     * Perform a raw register write
     */
    void writeRegister(uint8_t address, uint8_t value) {
        CommunicationLockGuard _ = lock();
        return writeRegisterRaw(address, value);
    }

    /**
     * Perform a direct register read, assuming the transaction lock is already held
     */
    template <typename R>
    auto &readDirect(R &reg) {
        static_assert(R::mode != detail::RegisterMode::Write, "register cannot be read");
        assert(locked);
        reg.raw() = readRegisterRaw(reg.addr);
        return reg.value;
    }

    /**
     * Perform a register read
     */
    template <typename R>
    auto &read(R &reg) {
        CommunicationLockGuard _ = lock();
        return readDirect(reg);
    }

    /**
     * Perform a direct register write, assuming the transaction lock is already held
     */
    template <typename R>
    void writeDirect(R &reg) {
        static_assert(R::mode != detail::RegisterMode::Read, "register cannot be written");
        assert(locked);
        writeRegisterRaw(reg.addr, reg.raw());
    }

    /**
     * Perform a register write
     */
    template <typename R>
    void write(R &reg) {
        CommunicationLockGuard _ = lock();
        writeDirect(reg);
    }

    /**
     * Perform an atomic register write operation
     */
    template <typename R, typename F>
    void modify(R &reg, F func) {
        CommunicationLockGuard _ = lock();
        func(reg.value);
        writeDirect(reg);
    }
};

} // namespace driver::tistepper::detail
