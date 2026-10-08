#pragma once

#include <cstdint>
#include <algorithm>
#include <concepts>
#include <limits>
#include <optional>

#include <openprinttag/opt_defines.hpp>

namespace openprinttag {

/// Reader-specific identifier for a tag the reader is managing
using TagID = uint8_t;

/// One reader can have multiple independent antennas
using ReaderAntenna = uint8_t;

static constexpr TagID invalid_nfc_tag = -1;

/// NFC analog for size_t
using PayloadPos = uint16_t;

class UncheckedPayloadSpan;

/// std::span analog for the OPT data
struct PayloadSpan {

public:
    PayloadPos offset = 0;
    PayloadPos size = 0;

public:
    /// \returns the span in a form suitable for arithmetic without PayloadPos over/underflows
    constexpr UncheckedPayloadSpan unchecked() const;

    constexpr bool contains(const PayloadSpan &subspan) const;

    constexpr bool operator==(const PayloadSpan &) const = default;
};

/// Position arithmetic on tag-provided values, free of PayloadPos over/underflows.
/// Intermediate results may go out of the PayloadPos range; checked() tells whether the final one fits.
class UncheckedPayloadPos {

public:
    constexpr UncheckedPayloadPos() = default;

    /// Unsigned values of up to 16 bits
    template <typename T>
        requires(std::same_as<T, uint8_t> || std::same_as<T, uint16_t>)
    constexpr UncheckedPayloadPos(T pos)
        : value_(pos) {}

    /// Compile-time constants of any integral type, clamped to the saturation limit
    consteval UncheckedPayloadPos(std::intmax_t pos)
        : value_(static_cast<int32_t>(std::clamp<std::intmax_t>(pos, -saturation_limit, saturation_limit))) {}

    /// \returns the position, or nullopt if it is outside of the PayloadPos range
    constexpr std::optional<PayloadPos> checked() const {
        if (value_ < 0 || value_ > std::numeric_limits<PayloadPos>::max()) {
            return std::nullopt;
        }
        return static_cast<PayloadPos>(value_);
    }

    friend constexpr UncheckedPayloadPos operator+(UncheckedPayloadPos a, UncheckedPayloadPos b) {
        return saturated(a.value_ + b.value_);
    }

    friend constexpr UncheckedPayloadPos operator-(UncheckedPayloadPos a, UncheckedPayloadPos b) {
        return saturated(a.value_ - b.value_);
    }

    constexpr UncheckedPayloadPos &operator+=(UncheckedPayloadPos other) {
        return *this = *this + other;
    }

    constexpr auto operator<=>(const UncheckedPayloadPos &) const = default;

private:
    /// Values stay within the limit, so a sum or difference of two fits int32_t
    static constexpr int32_t saturation_limit = std::numeric_limits<int32_t>::max() / 2;

    static constexpr UncheckedPayloadPos saturated(int32_t value) {
        UncheckedPayloadPos result;
        result.value_ = std::clamp(value, -saturation_limit, saturation_limit);
        return result;
    }

private:
    int32_t value_ = 0;
};

/// PayloadSpan analog built on UncheckedPayloadPos
class UncheckedPayloadSpan {

public:
    /// If \p end < \p offset, the resulting size is negative
    static constexpr UncheckedPayloadSpan from_offset_end(UncheckedPayloadPos offset, UncheckedPayloadPos end) {
        return UncheckedPayloadSpan {
            .offset = offset,
            .size = end - offset,
        };
    }

    UncheckedPayloadPos offset;
    UncheckedPayloadPos size;

    constexpr UncheckedPayloadPos end() const {
        return offset + size;
    }

    constexpr bool contains(const UncheckedPayloadSpan &subspan) const {
        return (subspan.offset >= offset) && (subspan.size >= 0) && (subspan.end() <= end());
    }

    constexpr UncheckedPayloadSpan added_offset(UncheckedPayloadPos added_offset) const {
        return UncheckedPayloadSpan {
            .offset = offset + added_offset,
            .size = size,
        };
    }

    /// \returns the span, or nullopt if its offset, size or end is outside of the PayloadPos range
    constexpr std::optional<PayloadSpan> checked() const {
        const auto checked_offset = offset.checked();
        const auto checked_size = size.checked();
        if (!checked_offset.has_value() || !checked_size.has_value() || !end().checked().has_value()) {
            return std::nullopt;
        }
        return PayloadSpan { .offset = *checked_offset, .size = *checked_size };
    }
};

constexpr UncheckedPayloadSpan PayloadSpan::unchecked() const {
    return UncheckedPayloadSpan { .offset = offset, .size = size };
}

constexpr bool PayloadSpan::contains(const PayloadSpan &subspan) const {
    return unchecked().contains(subspan.unchecked());
}

struct TagPayloadSpan {

public:
    TagID tag = invalid_nfc_tag;
    PayloadSpan span;

public:
    constexpr bool contains(const TagPayloadSpan &subspan) const {
        return (tag == subspan.tag) && span.contains(subspan.span);
    }
};

struct TagField {
    TagID tag;
    Section section;
    Field field;
};

} // namespace openprinttag
