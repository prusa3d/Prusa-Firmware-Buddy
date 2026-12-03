/// @file
#pragma once

#include <algorithm>
#include <cstdint>

namespace tool_offset_calibration {

/// Nozzle temperatures of a tool after its purge in the nozzle cleaner
struct NozzleCleanerTemperatures {
    int16_t deep_clean; ///< For the wipe
    int16_t z_probing; ///< Cooled down to after the wipe, for the Z probing that follows
};

/// The wipe runs where the filament is soft, so that it takes off what the purge left on the nozzle.
/// At the probing temperature, the leftovers of a high-temperature filament are rigid and stay on.
/// Z is still probed cold, at one temperature for (nearly) all filaments: a hot nozzle oozes onto
/// the bed, and its thermal expansion would end up in the offsets between the tools.
///
/// @param nozzle_temp printing temperature of the filament, which the purge runs at
/// @param preheat_temp preheat temperature of the filament: soft, but not flowing
/// @param z_probing_limit the highest temperature to probe Z at
constexpr NozzleCleanerTemperatures nozzle_cleaner_temperatures(int16_t nozzle_temp, int16_t preheat_temp, int16_t z_probing_limit) {
    const int16_t z_probing = std::min(preheat_temp, z_probing_limit);
    const int16_t soft_temp = std::max(preheat_temp, z_probing_limit);
    return {
        // Between its neighbors: no hotter than the purge, no colder than the probing
        .deep_clean = std::max(z_probing, std::min(nozzle_temp, soft_temp)),
        .z_probing = z_probing,
    };
}

} // namespace tool_offset_calibration
