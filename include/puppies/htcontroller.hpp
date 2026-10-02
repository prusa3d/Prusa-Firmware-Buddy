/// @file
#pragma once

#include "PuppyModbus.hpp"

#include <atomic>
#include <freertos/mutex.hpp>
#include <htcontroller/modbus.hpp>
#include <optional>
#include <otp/types.hpp>

namespace buddy::puppies {

/// Master-side driver for the XL chamber heater controller puppy.
///
/// The controller sits in the sixth dwarf dock and is optional: is_enabled()
/// reflects whether the puppy bootstrap discovered one.
class HtController final {
public:
    /// Read the status block to verify the controller answers at its Modbus address.
    CommunicationStatus ping(PuppyModbus &);

    /// Initial post-bootstrap scan; currently just ping().
    CommunicationStatus initial_scan(PuppyModbus &);

    /// Periodic refresh from the puppy task.
    CommunicationStatus refresh(PuppyModbus &);

    /// Last status block the controller sent; nullopt until the first
    /// successful read, and again after one fails.
    [[nodiscard]] std::optional<htcontroller::modbus::Status> get_status() const;

    void set_otp(const OTP_v5 &);
    [[nodiscard]] OTP_v5 get_otp() const;

    [[nodiscard]] bool is_enabled() const { return enabled.load(); }
    void set_enabled(bool e) { enabled.store(e); }

private:
    mutable freertos::Mutex mutex;
    std::atomic<bool> enabled { false };
    OTP_v5 otp = {};

    using Status = htcontroller::modbus::Status;
    ModbusInputRegisterBlock<Status::address, Status> status;

    /// Whether `status` holds a value the controller actually sent.
    bool status_valid = false;

    CommunicationStatus refresh_input(PuppyModbus &, uint32_t max_age);
};

extern HtController htcontroller;

} // namespace buddy::puppies
