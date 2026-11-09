/// @file
#include <feature/wastebin_watcher/wastebin_volumes.hpp>

#include <algorithm>
#include <cmath>

namespace wastebin_volumes {

namespace {
    static_assert(std::ranges::is_sorted(BLOB_VOLUMES, {}, &BlobVolume::nozzle_diameter_mm));

    /// Absorbs float noise in diameters meant to equal a BLOB_VOLUMES one
    constexpr float DIAMETER_TOLERANCE_MM = 0.01f;
} // namespace

float blob_relative_volume(float nozzle_diameter_mm) {
    if (std::isnan(nozzle_diameter_mm) || nozzle_diameter_mm <= 0.f) {
        return 1.f;
    }

    const BlobVolume *match = &BLOB_VOLUMES.front();
    for (const BlobVolume &known : BLOB_VOLUMES) {
        if (known.nozzle_diameter_mm <= nozzle_diameter_mm + DIAMETER_TOLERANCE_MM) {
            match = &known;
        }
    }
    return match->relative_volume;
}

float mean_blob_relative_volume(std::span<const float> nozzle_diameters_mm) {
    if (nozzle_diameters_mm.empty()) {
        return 1.f;
    }

    float sum = 0.f;
    for (const float nozzle_diameter_mm : nozzle_diameters_mm) {
        sum += blob_relative_volume(nozzle_diameter_mm);
    }
    return sum / static_cast<float>(nozzle_diameters_mm.size());
}

} // namespace wastebin_volumes
