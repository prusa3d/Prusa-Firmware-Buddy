/// @file
#pragma once

#include <cstdint>

namespace buddy {

/// When the lights dim down
enum class DimmingMode : uint8_t {
    never = 0, ///< Lights stay bright
    always = 1, ///< Lights dim down when the printer is idle
    not_printing = 2, ///< Lights dim down when the printer is idle, but not while printing
    _cnt = 3
};

} // namespace buddy
