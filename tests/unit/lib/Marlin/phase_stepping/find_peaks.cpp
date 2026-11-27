/// @file
#include <catch2/catch_test_macros.hpp>

#include <feature/phase_stepping/find_peaks.hpp>

#include <vector>

using namespace phase_stepping;

namespace {

constexpr float min_prominence = 0.2f;

/// Signal that has a zero between and around the peaks, so the prominence of a peak is its height divided by the highest peak.
/// The peak i is at the index 2 * i + 1. The peaks are found from the highest index down, so the leftmost one is the last.
std::vector<float> signal_with_peaks(const std::vector<float> &peak_heights) {
    std::vector<float> signal(2 * peak_heights.size() + 1, 0.f);
    for (size_t i = 0; i < peak_heights.size(); i++) {
        signal[2 * i + 1] = peak_heights[i];
    }
    return signal;
}

/// Checks the found peaks against the expected signal indices, strongest first, and returns them.
auto require_peaks(const std::vector<float> &signal, const std::vector<size_t> &expected_indices) {
    const auto peaks = find_peaks(signal.begin(), signal.end(), min_prominence);

    REQUIRE(peaks.size() <= max_peaks_per_harmonic);
    REQUIRE(peaks.size() == expected_indices.size());
    for (size_t i = 0; i < peaks.size(); i++) {
        CHECK(peaks[i].idx == expected_indices[i]);
        if (i > 0) {
            CHECK(peaks[i - 1].prominence >= peaks[i].prominence);
        }
    }
    return peaks;
}

} // namespace

TEST_CASE("Fifth peak weaker than all four is skipped", "[phase_stepping][find_peaks]") {
    require_peaks(signal_with_peaks({ 0.3f, 1.0f, 0.8f, 0.6f, 0.5f }), { 3, 5, 7, 9 });
}

TEST_CASE("Fifth peak stronger than all four replaces the weakest", "[phase_stepping][find_peaks]") {
    require_peaks(signal_with_peaks({ 1.0f, 0.8f, 0.7f, 0.6f, 0.5f }), { 1, 3, 5, 7 });
}

TEST_CASE("Fifth peak between two kept peaks replaces the weakest", "[phase_stepping][find_peaks]") {
    require_peaks(signal_with_peaks({ 0.65f, 1.0f, 0.8f, 0.6f, 0.5f }), { 3, 5, 1, 7 });
}

TEST_CASE("Fifth peak just above the weakest replaces it", "[phase_stepping][find_peaks]") {
    require_peaks(signal_with_peaks({ 0.55f, 1.0f, 0.8f, 0.6f, 0.5f }), { 3, 5, 7, 1 });
}

TEST_CASE("Fifth peak equal to the weakest is skipped", "[phase_stepping][find_peaks]") {
    const std::vector<float> peak_heights { 0.5f, 1.0f, 0.8f, 0.6f, 0.5f };
    REQUIRE(peak_heights.front() == peak_heights.back());

    const auto peaks = require_peaks(signal_with_peaks(peak_heights), { 3, 5, 7, 9 });

    // The highest peak is 1.0, so a peak prominence equals its height.
    REQUIRE(peaks.back().prominence == peak_heights.back());
}

TEST_CASE("Fewer peaks than the maximum are all kept", "[phase_stepping][find_peaks]") {
    require_peaks(signal_with_peaks({ 0.4f, 1.0f, 0.8f, 0.6f }), { 3, 5, 7, 1 });
    require_peaks(signal_with_peaks({ 0.4f, 1.0f, 0.8f }), { 3, 5, 1 });
}

TEST_CASE("More candidates than one segment of the candidate storage", "[phase_stepping][find_peaks]") {
    std::vector<float> peak_heights;
    for (size_t i = 0; i < 100; i++) {
        peak_heights.push_back(0.3f + 0.007f * static_cast<float>(i));
    }
    require_peaks(signal_with_peaks(peak_heights), { 199, 197, 195, 193 });
}

TEST_CASE("No prominent peak returns the highest value", "[phase_stepping][find_peaks]") {
    const std::vector<float> signal { 0.f, 0.1f, 0.f, 0.1f, 0.f, 1.f };
    const auto peaks = find_peaks(signal.begin(), signal.end(), min_prominence);

    REQUIRE(peaks.size() == 1);
    CHECK(peaks[0].idx == 5);
    CHECK(peaks[0].prominence == 1.f);
}

TEST_CASE("Too short signal has no peaks", "[phase_stepping][find_peaks]") {
    const std::vector<float> signal { 0.f, 1.f };
    CHECK(find_peaks(signal.begin(), signal.end(), min_prominence).empty());
}
