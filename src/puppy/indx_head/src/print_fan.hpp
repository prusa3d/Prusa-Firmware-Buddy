/// @file
#pragma once

#include <fanctl/CFanCtlCommon.hpp>

namespace print_fan {

/// Print fan driven by software PWM; its tick() must run at 1 kHz
CFanCtlCommon &instance();

} // namespace print_fan
