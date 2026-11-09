#include <feature/wastebin_watcher/wastebin_volumes.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace wastebin_volumes;
using Catch::Approx;

TEST_CASE("wastebin_volumes::blob_relative_volume") {
    SECTION("0.4 mm nozzle is the unit") {
        CHECK(blob_relative_volume(0.4f) == 1.f);
    }

    SECTION("Unknown diameter counts as the unit") {
        CHECK(blob_relative_volume(std::numeric_limits<float>::quiet_NaN()) == 1.f);
        CHECK(blob_relative_volume(0.f) == 1.f);
        CHECK(blob_relative_volume(-0.4f) == 1.f);
    }

    SECTION("Hits the known nozzles despite float noise") {
        for (const BlobVolume &known : BLOB_VOLUMES) {
            CHECK(blob_relative_volume(known.nozzle_diameter_mm) == known.relative_volume);
            CHECK(blob_relative_volume(known.nozzle_diameter_mm - 0.001f) == known.relative_volume);
            CHECK(blob_relative_volume(known.nozzle_diameter_mm + 0.001f) == known.relative_volume);
        }
    }

    SECTION("Takes the closest smaller known nozzle") {
        for (size_t i = 1; i < BLOB_VOLUMES.size(); ++i) {
            const BlobVolume &smaller = BLOB_VOLUMES[i - 1];
            const BlobVolume &bigger = BLOB_VOLUMES[i];
            CHECK(blob_relative_volume((smaller.nozzle_diameter_mm + bigger.nozzle_diameter_mm) / 2) == smaller.relative_volume);
        }
        CHECK(blob_relative_volume(0.5f) == blob_relative_volume(0.4f));
    }

    SECTION("Clamps to the known nozzles") {
        CHECK(blob_relative_volume(BLOB_VOLUMES.front().nozzle_diameter_mm / 2) == BLOB_VOLUMES.front().relative_volume);
        CHECK(blob_relative_volume(BLOB_VOLUMES.back().nozzle_diameter_mm * 2) == BLOB_VOLUMES.back().relative_volume);
    }

    SECTION("Grows with the diameter") {
        float previous = blob_relative_volume(0.1f);
        for (float diameter_mm = 0.15f; diameter_mm < 1.5f; diameter_mm += 0.05f) {
            const float relative_volume = blob_relative_volume(diameter_mm);
            CHECK(relative_volume >= previous);
            previous = relative_volume;
        }
    }
}

TEST_CASE("wastebin_volumes::mean_blob_relative_volume") {
    SECTION("No nozzles count as the unit") {
        CHECK(mean_blob_relative_volume({}) == 1.f);
    }

    SECTION("Single nozzle") {
        const float diameters_mm[] { 0.8f };
        CHECK(mean_blob_relative_volume(diameters_mm) == Approx(blob_relative_volume(0.8f)));
    }

    SECTION("Mixed nozzles average") {
        const float diameters_mm[] { 0.4f, 0.6f, 0.8f, std::numeric_limits<float>::quiet_NaN() };
        CHECK(mean_blob_relative_volume(diameters_mm) == Approx((blob_relative_volume(0.4f) + blob_relative_volume(0.6f) + blob_relative_volume(0.8f) + 1.f) / 4));
    }
}
