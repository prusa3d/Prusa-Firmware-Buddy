/// @file
#pragma once

#include <algorithm>
#include <cstdint>

/// How much warmer than the chamber thermistor the print area is, in milli-C: a fraction (gain, per-mille) of the
/// bed's rise over the thermistor. A bed no warmer than the thermistor adds nothing; the rise counts only up to
/// rise_max_milli_k, beyond which the correction holds. A gain of at most 1000 and a rise_max_milli_k below
/// 2'000'000 keep the product within int32_t.
constexpr int32_t chamber_correction_milli_c(int32_t gain_permille, int32_t bed_milli_c, int32_t thermistor_milli_c, int32_t rise_max_milli_k) {
    const int32_t rise = std::clamp<int32_t>(bed_milli_c - thermistor_milli_c, 0, rise_max_milli_k);
    return gain_permille * rise / 1000;
}
