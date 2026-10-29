/// @file
#pragma once

#include <bit>
#include <cstdint>
#include <type_traits>

/// A value kept twice, as itself and as its bitwise inverse, so that a flipped bit in either copy is noticed.
///
/// THE THREAT. A bit in SRAM or in a peripheral register can change by itself: a particle hit, a supply glitch, an
/// electromagnetic pulse. It is silent, and the firmware keeps running with a value nobody wrote. Not covered here:
/// two flips in related words at the same time, code in flash (it has ECC) and the program flow (the hardware
/// watchdog and the fault handlers reset the board).
///
/// FOUR TECHNIQUES, in the order to try them:
///
/// 0. Eliminate the variable. A RAM copy of a flash constant, a stored value whose source is re-read anyway, a flag
///    that could be computed: each is one more word that can flip.
/// 1. Re-assert from an outside truth every cycle: a command the master rewrites, a register that can be read back,
///    a constant in flash. A flip then lives one cycle at most. Write output pins every cycle, in both directions,
///    and keep no software mirror of a pin or a register. Two copies of one fact can disagree.
/// 2. Bound it. One flipped bit can push a 32-bit deadline or timestamp 24 days away. A wait clamped to its longest
///    legitimate value every cycle, or a small saturating counter, can only be off by a known, small amount.
/// 3. Store it redundantly, with this class. For state with no outside truth: a fault latch, a measured baseline,
///    a value solved from measurements. One flipped bit in either copy is detected, and so is any odd number of
///    flips in one copy.
///
/// USING THIS CLASS. It only detects. The owner of the variable reads it through one accessor that checks
/// consistent() and applies the reaction, documented there. Only the owner knows the safe value. From mild to hard:
/// take the safe union of both copies (a fault latch, where a flip may add a fault but never remove one), measure or
/// solve the value again, fall back to a known safe value, reset the board (a pointer or a configuration binding,
/// which nothing can repair). Prefer a local repair when it is strictly on the safe side. A reset usually costs more
/// than the corrupted value.
///
/// NOT COVERED: the same bit flipped in both copies, an even number of flips in one copy, a flip between set() and
/// a read in the same expression. Peripheral registers are locked where the silicon allows and verified with
/// register_image.hpp. SRAM parity or ECC, where the MCU has it, is the first layer and this class the second.
namespace safety {

template <typename T>
class Redundant final {
    static_assert(std::is_trivially_copyable_v<T>, "the value is stored as its bits");
    static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8, "no unsigned type of this size");

public:
    /// The unsigned type both copies are kept in
    using Bits = std::conditional_t<sizeof(T) == 1, uint8_t,
        std::conditional_t<sizeof(T) == 2, uint16_t,
            std::conditional_t<sizeof(T) == 4, uint32_t, uint64_t>>>;

    constexpr Redundant()
        : Redundant(T {}) {}
    constexpr explicit Redundant(T value) { set(value); }

    constexpr void set(T value) {
        bits_ = to_bits(value);
        inverse_ = static_cast<Bits>(~bits_);
    }

    /// True while the two copies are each other's inverse. Check it before trusting value().
    [[nodiscard]] constexpr bool consistent() const {
        return static_cast<Bits>(bits_ ^ inverse_) == static_cast<Bits>(~Bits { 0 });
    }

    /// The value as the primary copy holds it, meaningful only while consistent()
    [[nodiscard]] constexpr T value() const { return from_bits(bits_); }
    /// The value as the inverse copy holds it, for the owner's reaction and its log line
    [[nodiscard]] constexpr T inverse_value() const { return from_bits(static_cast<Bits>(~inverse_)); }

private:
    // A bool is stored as 0 or 1 and read back as != 0, so a flipped bit can never produce a bool that is neither
    // true nor false. A pointer goes through uintptr_t because std::bit_cast does not convert pointers to integers
    // of a different size.
    static constexpr Bits to_bits(T value) {
        if constexpr (std::is_same_v<T, bool>) {
            return value ? Bits { 1 } : Bits { 0 };
        } else if constexpr (std::is_pointer_v<T>) {
            return static_cast<Bits>(std::bit_cast<uintptr_t>(value));
        } else {
            return std::bit_cast<Bits>(value);
        }
    }

    static constexpr T from_bits(Bits bits) {
        if constexpr (std::is_same_v<T, bool>) {
            return bits != 0;
        } else if constexpr (std::is_pointer_v<T>) {
            return std::bit_cast<T>(static_cast<uintptr_t>(bits));
        } else {
            return std::bit_cast<T>(bits);
        }
    }

    Bits bits_ {};
    Bits inverse_ {};
};

} // namespace safety
