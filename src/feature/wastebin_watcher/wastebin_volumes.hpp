/// @file
#pragma once

#include <array>
#include <span>

/// How much the nozzle cleaner sequences fill the wastebin, relative to the blob of a 0.4 mm nozzle tool change (a pellet).
namespace wastebin_volumes {

struct BlobVolume {
    float nozzle_diameter_mm;
    float relative_volume;
};

/// Tool changes of the reference 0.4 mm nozzle that fill the standard cleaner. Measured 3500, taken with a margin.
inline constexpr float REFERENCE_TOOLCHANGES_TO_FILL = 3000;

/// Relative volume of the blob of a nozzle that fills the standard cleaner in the given number of tool changes
constexpr BlobVolume blob_volume_from_fill(float nozzle_diameter_mm, float toolchanges_to_fill) {
    return { nozzle_diameter_mm, REFERENCE_TOOLCHANGES_TO_FILL / toolchanges_to_fill };
}

/// Relative volume of a tool change blob per nozzle diameter, sorted by the diameter. From the measured
/// tool changes that fill the standard cleaner.
inline constexpr std::array BLOB_VOLUMES {
    blob_volume_from_fill(0.25f, 3500),
    blob_volume_from_fill(0.4f, REFERENCE_TOOLCHANGES_TO_FILL),
    blob_volume_from_fill(0.6f, 2500),
    blob_volume_from_fill(0.8f, 1900),
};

/// Relative volume of a purge. It extrudes the same length of filament with every nozzle.
/// Estimated from the purged filament length and the weight of a 0.4 mm pellet, not measured in the bin.
inline constexpr float PURGE_RELATIVE_VOLUME = 8.6f;

/// Relative volume of an auto retract ramming over the bin. It extrudes the same length of filament with every nozzle.
/// Estimated from the rammed filament length relative to the purge, not measured in the bin.
inline constexpr float RAMMING_RELATIVE_VOLUME = 2.8f;

/// Relative volume of a tool change blob of a nozzle with the given diameter: that of the closest
/// BLOB_VOLUMES nozzle not bigger than it, the smallest one for nozzles below them all. An unknown
/// (NaN) or non-positive diameter counts as the reference 0.4 mm nozzle.
///
/// For example, with 0.25, 0.4, 0.6 and 0.8 mm nozzles in BLOB_VOLUMES:
/// - 0.4 mm counts as 0.4 mm, so does 0.5 mm
/// - 0.3 mm and 0.1 mm count as 0.25 mm
/// - 1.0 mm counts as 0.8 mm
/// - NaN counts as 1.0
float blob_relative_volume(float nozzle_diameter_mm);

/// Mean blob_relative_volume() of the given nozzles. No nozzles count as the reference 0.4 mm nozzle.
float mean_blob_relative_volume(std::span<const float> nozzle_diameters_mm);

} // namespace wastebin_volumes
