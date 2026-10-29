/// @file
#pragma once

#include <cstdint>
#include <cstdlib>
#include <span>

namespace safety {

/// One peripheral register and the bits it has to hold.
///
/// A peripheral register can lose a bit like any SRAM cell, but it cannot be stored redundantly: the hardware acts
/// on the register itself. So it is locked where the silicon allows, and the rest is compared with an image of what
/// the firmware configured. The images are constexpr tables in flash (under ECC), not RAM copies that need
/// protection too. That is why the register is an address: a pointer cast from a peripheral base is not a constant
/// expression, an address computed from the base and offsetof is.
///
/// The table only says what is expected. The caller decides what to do about a mismatch.
struct RegisterImage {
    /// An expected bit outside the mask could never hold, and it is what a swapped mask and value look like. In a
    /// constexpr table it does not compile.
    constexpr RegisterImage(uintptr_t address, uint32_t mask, uint32_t expected, const char *name)
        : address(address)
        , mask(mask)
        , expected(expected)
        , name(name) {
        if ((expected & ~mask) != 0) {
            std::abort();
        }
    }

    uintptr_t address; ///< the register
    uint32_t mask; ///< the bits that matter, the others are free to change at runtime
    uint32_t expected; ///< the value of the masked bits
    const char *name; ///< for the log line

    [[nodiscard]] uint32_t read() const noexcept { return *reinterpret_cast<const volatile uint32_t *>(address); }
    [[nodiscard]] bool holds() const noexcept { return (read() & mask) == expected; }
};

/// The first image whose register does not hold, or nullptr when every one does. Reads only.
[[nodiscard]] inline const RegisterImage *first_mismatch(std::span<const RegisterImage> images) noexcept {
    for (const RegisterImage &image : images) {
        if (!image.holds()) {
            return &image;
        }
    }
    return nullptr;
}

} // namespace safety
