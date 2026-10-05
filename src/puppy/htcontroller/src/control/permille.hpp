#pragma once

#include <cstdint>

// Per-mille is the unit every duty in this firmware is expressed in. The control path is integer arithmetic because
// this M0+ has no FPU and each float operation is a library call; the thermistor's beta model is the one exception,
// a few conversions per window.
//
// It lives in a header of its own so the control classes that use it -- the limiter, the regulator -- do not have to
// include a driver, and therefore not the HAL, which keeps them compilable on a host.
constexpr uint16_t PERMILLE_MAX = 1000;
