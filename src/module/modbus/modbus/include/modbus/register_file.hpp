/// @file
#pragma once

#include <cstring>
#include <modbus/modbus.hpp>
#include <modbus/traits.hpp>
#include <span>
#include <type_traits>
#include <utility>

/// Helpers for serving whole register files (see modbus/traits.hpp) from
/// Callbacks::read_registers / Callbacks::write_registers.
///
/// A request has to cover exactly one whole register file, partial reads and
/// writes are rejected with IllegalAddress. This keeps every file consistent:
/// the master never observes a file that is half updated.
///
/// Usage:
///     Status read_registers(uint16_t address, std::span<uint16_t> out) final {
///         return modbus::read_register_file<StatusRegs, InfoRegs>(address, out, [](auto &file) { fill(file); });
///     }
///     Status write_registers(uint16_t address, std::span<const uint16_t> in) final {
///         return modbus::write_register_file<ControlRegs>(address, in, [](const auto &file) { return apply(file); });
///     }
/// The read callback fills the (zero initialized) file, the write callback
/// validates and applies it and returns a Callbacks::Status.

namespace modbus {

namespace detail {

    template <RegisterFile RF, typename Callback>
    Callbacks::Status read_single_register_file(uint16_t address, std::span<uint16_t> out, Callback &&callback) {
        if (RF::address != address || out.size_bytes() != sizeof(RF)) {
            return Callbacks::Status::IllegalAddress;
        }
        RF file {};
        callback(file);
        memcpy(out.data(), &file, sizeof(RF));
        return Callbacks::Status::Ok;
    }

    template <RegisterFile RF, typename Callback>
    Callbacks::Status write_single_register_file(uint16_t address, std::span<const uint16_t> in, Callback &&callback) {
        if (RF::address != address || in.size_bytes() != sizeof(RF)) {
            return Callbacks::Status::IllegalAddress;
        }
        RF file;
        memcpy(&file, in.data(), sizeof(RF));
        return callback(std::as_const(file));
    }

} // namespace detail

/// Serve a read of one of the register files RFs...
template <RegisterFile... RFs, typename Callback>
Callbacks::Status read_register_file(uint16_t address, std::span<uint16_t> out, Callback &&callback) {
    Callbacks::Status result = Callbacks::Status::IllegalAddress;
    const auto handled_by = [&](auto file) {
        result = detail::read_single_register_file<typename decltype(file)::type>(address, out, callback);
        return result != Callbacks::Status::IllegalAddress;
    };
    // Try the files one by one, stop at the first one that handles the request
    (handled_by(std::type_identity<RFs> {}) || ...);
    return result;
}

/// Serve a write to one of the register files RFs...
template <RegisterFile... RFs, typename Callback>
Callbacks::Status write_register_file(uint16_t address, std::span<const uint16_t> in, Callback &&callback) {
    Callbacks::Status result = Callbacks::Status::IllegalAddress;
    const auto handled_by = [&](auto file) {
        result = detail::write_single_register_file<typename decltype(file)::type>(address, in, callback);
        return result != Callbacks::Status::IllegalAddress;
    };
    // Try the files one by one, stop at the first one that handles the request
    (handled_by(std::type_identity<RFs> {}) || ...);
    return result;
}

} // namespace modbus
