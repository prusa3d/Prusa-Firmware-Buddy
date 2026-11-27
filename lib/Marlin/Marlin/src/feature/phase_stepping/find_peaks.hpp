/// @file
#pragma once

#include <inplace_vector.hpp>
#include <sfl/segmented_vector.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <type_traits>

namespace phase_stepping {

/// Maximum number of peaks to keep per harmonic.
/// Keeping fewer peaks reduces memory use and the O(N*M) anchor search of the harmonic matching.
inline constexpr size_t max_peaks_per_harmonic = 4;

struct SignalPeak {
    size_t idx;
    float prominence;
};

/// Finds local peaks in the signal given by a pair of random-access iterators to float.
/// Returns at most max_peaks_per_harmonic peaks sorted by prominence (descending).
/// Prominence is relative to the highest sample of the signal.
/// Returns no peaks for fewer than 3 samples, and only the highest sample if no peak reaches min_prominence.
/// Uses a two-pass approach to avoid O(N) auxiliary arrays for the minimums left and right of a peak.
template <typename It>
stdext::inplace_vector<SignalPeak, max_peaks_per_harmonic> find_peaks(It begin, It end, float min_prominence) {
    static_assert(std::is_same_v<typename std::iterator_traits<It>::value_type, float>);
    static_assert(std::is_same_v<typename std::iterator_traits<It>::iterator_category, std::random_access_iterator_tag>);

    const size_t signal_size = std::distance(begin, end);
    auto signal_val = [begin](size_t i) { return *(begin + i); };

    if (signal_size < 3) {
        return {};
    }

    // Forward pass: find local maxima, record their left_min values, and track
    // signal_max. There are at most signal_size/2 candidates.
    struct PeakCandidate {
        size_t idx;
        float left_min;
    };
    sfl::segmented_vector<PeakCandidate, 64> candidates;
    float signal_max = signal_val(0);
    float running_left_min = signal_val(0);

    for (size_t i = 1; i < signal_size; i++) {
        float val = signal_val(i);
        signal_max = std::max(signal_max, val);
        running_left_min = std::min(running_left_min, val);
        if (i < signal_size - 1 && val > signal_val(i - 1) && val > signal_val(i + 1)) {
            candidates.push_back({ i, running_left_min });
        }
    }

    // Backward pass: walk the signal backward to compute running right_min.
    // When we reach a candidate's index, compute its prominence and insert
    // into the bounded result sorted by prominence (descending).
    stdext::inplace_vector<SignalPeak, max_peaks_per_harmonic> peaks;
    float running_right_min = signal_val(signal_size - 1);
    size_t cand_cursor = candidates.size();

    for (size_t i = signal_size - 2; i >= 1 && cand_cursor > 0; i--) {
        running_right_min = std::min(running_right_min, signal_val(i));
        if (candidates[cand_cursor - 1].idx != i) {
            // Not a peak position, just updating running_right_min
            continue;
        }

        cand_cursor--;
        float abs_prominence = signal_val(i) - std::min(candidates[cand_cursor].left_min, running_right_min);
        float prominence = abs_prominence / signal_max;

        if (prominence < min_prominence) {
            continue;
        }

        // Insert into bounded container, maintaining descending prominence order
        auto ins_pos = std::upper_bound(peaks.begin(), peaks.end(), prominence,
            [](float p, const SignalPeak &peak) { return p > peak.prominence; });
        if (peaks.size() < max_peaks_per_harmonic) {
            peaks.insert(ins_pos, SignalPeak { i, prominence });
        } else if (ins_pos != peaks.begin()) {
            // Better than the worst peak; drop the worst and insert
            peaks.pop_back();
            peaks.insert(ins_pos, SignalPeak { i, prominence });
        }
        // else: worse than all kept peaks, skip
    }

    if (peaks.empty()) {
        // No prominent peak found; return the highest value as fallback
        size_t max_idx = std::distance(begin, std::max_element(begin, end));
        return { SignalPeak { max_idx, 1.f } };
    }

    return peaks;
}

} // namespace phase_stepping
