#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>
#include <option/has_dwarf.h>
#include <option/has_puppy_modularbed.h>
#include <option/has_xbuddy_extension.h>
#include <option/has_puppies.h>
#include <option/has_indx_head.h>
#include <option/has_xl_can.h>
#include <option/has_htcontroller.h>

namespace buddy::puppies {

static_assert(HAS_PUPPIES(), "Why do you include this file if you don't use any puppies");

inline constexpr int max_bootstrap_perc { 90 };

enum PuppyType : size_t {
    DWARF,
    MODULARBED,
    INDX_HEAD,
    HTCONTROLLER,
};

/// Dock is a location where a Puppy can live
enum class Dock : uint8_t {
    /// Behind the XL_CAN on some pritners
    MODULAR_BED,
    DWARF_1,
    DWARF_2,
    DWARF_3,
    DWARF_4,
    DWARF_5,

    /// Chamber heater controller of the 5-tool XL. Takes the sixth dwarf
    /// dock: its reset line and bus addresses, which no XL uses for a tool.
    HTCONTROLLER,

    /// Custom bootstrap procedure
    /// Between the printer and INDX_HEAD/MMU on some printers
    /// Needs to be set up before bootstrapping these
    XBUDDY_EXTENSION,

    /// Behind the XBE
    INDX_HEAD,

    /// Custom bootstrap procedure, gutted-out variant of XBE
    /// Is between the printer and MODULAR_BED on some printers
    /// Needs to be set up before bootstrapping these
    /// Unlike the XBE, the presence is optional
    XL_CAN,
};

static_assert(std::to_underlying(Dock::HTCONTROLLER) == 6, "Must stay 7th puppy, it reuses the dwarf 6 dock wiring");
static_assert(std::to_underlying(Dock::XBUDDY_EXTENSION) == 7, "Must stay 8th puppy, because we are unable to do dynamic address assignment on startup on xBuddy");
static_assert(std::to_underlying(Dock::INDX_HEAD) == 8, "Must stay 9th puppy, because we are unable to do dynamic address assignment on startup on xBuddy");
static_assert(std::to_underlying(Dock::XL_CAN) == 9, "Reserved as 10th dock for the XLS XL-CAN, same as XBUDDY_EXTENSION");

// DOCKS is the set of puppies driven by the standard PuppyBootstrap loop.
// Some puppies (XL-CAN, XBE) have a custom bootstrap process and are not handled here.
#if HAS_PUPPY_MODULARBED() || HAS_DWARF() || HAS_INDX_HEAD() || HAS_HTCONTROLLER()
constexpr auto DOCKS = std::to_array({
    #if HAS_PUPPY_MODULARBED()
    Dock::MODULAR_BED,
    #endif
    #if HAS_DWARF()
        Dock::DWARF_1,
        Dock::DWARF_2,
        Dock::DWARF_3,
        Dock::DWARF_4,
        Dock::DWARF_5,
    #endif
    #if HAS_HTCONTROLLER()
        Dock::HTCONTROLLER,
    #endif
    #if HAS_INDX_HEAD()
        Dock::INDX_HEAD,
    #endif
});
#else
constexpr std::array<Dock, 0> DOCKS {};
#endif

using DockIterator = decltype(DOCKS)::const_iterator;

constexpr const char *to_string(Dock k) {
    switch (k) {
#if HAS_PUPPY_MODULARBED()
    case Dock::MODULAR_BED:
        return "MODULAR_BED";
#endif
#if HAS_DWARF()
    case Dock::DWARF_1:
        return "DWARF_1";
    case Dock::DWARF_2:
        return "DWARF_2";
    case Dock::DWARF_3:
        return "DWARF_3";
    case Dock::DWARF_4:
        return "DWARF_4";
    case Dock::DWARF_5:
        return "DWARF_5";
#endif
#if HAS_HTCONTROLLER()
    case Dock::HTCONTROLLER:
        return "HTCONTROLLER";
#endif
#if HAS_INDX_HEAD()
    case Dock::INDX_HEAD:
        return "INDX_HEAD";
#endif
    default:
        std::abort();
    }
    std::unreachable();
}

constexpr PuppyType to_puppy_type(Dock dock) {
    switch (dock) {
#if HAS_PUPPY_MODULARBED()
    case Dock::MODULAR_BED:
        return MODULARBED;
#endif
#if HAS_DWARF()
    case Dock::DWARF_1:
    case Dock::DWARF_2:
    case Dock::DWARF_3:
    case Dock::DWARF_4:
    case Dock::DWARF_5:
        return DWARF;
#endif
#if HAS_HTCONTROLLER()
    case Dock::HTCONTROLLER:
        return HTCONTROLLER;
#endif
#if HAS_INDX_HEAD()
    case Dock::INDX_HEAD:
        return INDX_HEAD;
#endif
    default:
        std::abort();
    }
    std::unreachable();
}

constexpr bool is_dynamicly_addressable(PuppyType puppy) {
    switch (puppy) {
#if HAS_PUPPY_MODULARBED()
    case MODULARBED:
        return true;
#endif
#if HAS_DWARF()
    case DWARF:
        return true;
#endif
#if HAS_INDX_HEAD()
    case INDX_HEAD:
        return false;
#endif
#if HAS_HTCONTROLLER()
    case HTCONTROLLER:
        return false;
#endif
    default:
        std::abort();
    }
    std::unreachable();
}

/// An optional dock may be empty or its puppy may fall silent at any time
/// without stopping the printer, so it is never part of the minimal puppy
/// configuration a bootstrap demands.
constexpr bool is_optional(Dock dock) {
    switch (dock) {
#if HAS_HTCONTROLLER()
    case Dock::HTCONTROLLER:
        return true;
#endif
    default:
        return false;
    }
}

#if HAS_DWARF()
static auto DWARFS = DOCKS | std::views::filter([](const auto dock) { return to_puppy_type(dock) == DWARF; });

constexpr size_t to_dwarf_index(Dock dock) {
    switch (dock) {
    case Dock::DWARF_1:
    case Dock::DWARF_2:
    case Dock::DWARF_3:
    case Dock::DWARF_4:
    case Dock::DWARF_5:
        return std::to_underlying(dock) - std::to_underlying(Dock::DWARF_1);
    default:
        std::abort();
    }
    std::unreachable();
}
#endif

struct PuppyInfo {
    const char *name;
    const char *fw_path;
    uint8_t hw_info_hwtype; //< expected hardware info in hwtype
};

// Data about each puppy type, indexed via PuppyType enum
inline constexpr PuppyInfo get_puppy_info(PuppyType puppy) {
    switch (puppy) {
#if HAS_DWARF()
    case DWARF:
        return {
            "dwarf",
            "/system/res/puppies/fw-dwarf.bin",
            42,
        };
#endif
#if HAS_PUPPY_MODULARBED()
    case MODULARBED:
        return {
            "modularbed",
            "/system/res/puppies/fw-modularbed.bin",
            43,
        };
#endif
#if HAS_INDX_HEAD()
    case INDX_HEAD:
        return {
            "indx_head",
            "/system/res/puppies/fw-indx_head.bin",
            45,
        };
#endif
#if HAS_HTCONTROLLER()
    case HTCONTROLLER:
        return {
            "htcontroller",
            "/system/res/puppies/fw-htcontroller.bin",
            47,
        };
#endif
    default:
        std::abort();
    }
    std::unreachable();
}

/// Get path on filesystem associated with given dock.
inline constexpr std::optional<const char *> get_crash_dump_path(Dock dock) {
    switch (dock) {
#if HAS_PUPPY_MODULARBED()
    case Dock::MODULAR_BED:
        return "/system/dump_modularbed.dmp";
#endif
#if HAS_DWARF()
    case Dock::DWARF_1:
        return "/system/dump_dwarf1.dmp";
    case Dock::DWARF_2:
        return "/system/dump_dwarf2.dmp";
    case Dock::DWARF_3:
        return "/system/dump_dwarf3.dmp";
    case Dock::DWARF_4:
        return "/system/dump_dwarf4.dmp";
    case Dock::DWARF_5:
        return "/system/dump_dwarf5.dmp";
#endif
#if HAS_INDX_HEAD()
    case Dock::INDX_HEAD:
        return {};
#endif
#if HAS_HTCONTROLLER()
    case Dock::HTCONTROLLER:
        return {};
#endif
    default:
        std::abort();
    }
    std::unreachable();
}

} // namespace buddy::puppies
