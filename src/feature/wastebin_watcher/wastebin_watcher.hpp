/// @file
#pragma once

#include <option/has_wastebin_fill_tracking.h>

#include <atomic>
#include <cstdint>
#include <optional>

#include <nozzle_cleaner.hpp>

// Compiled into the build only where the feature is enabled (added via CMake). A static_assert
// (instead of #if-ing the whole header) turns a stray include on a non-feature build into a hard
// error rather than silently nothing.
static_assert(HAS_WASTEBIN_FILL_TRACKING(), "wastebin_watcher.hpp included on a build without HAS_WASTEBIN_FILL_TRACKING()");

/**
 * Centralizes the INDX nozzle-cleaner wastebin fill policy: pellet accounting, mid-print full
 * detection (+ optional auto-pause), pre-print overfill projection and the per-print monitoring
 * state. The persistent pellet count lives in Odometer_s; this is the policy on top of it. Singleton.
 *
 * Thread-safety is marked per method below ("[Marlin thread only]" / "[Thread-safe]").
 */
class WastebinWatcher {
public:
    /// [Thread-safe] Singleton accessor.
    static WastebinWatcher &instance();

    /// [Marlin thread only] Account for what an executed nozzle cleaner sequence left in the bin.
    void account_sequence(nozzle_cleaner::Sequence seq);

    /// [Marlin thread only] Account for an auto retract ramming done over the bin.
    void account_ramming();

    /// [Marlin thread only] G12: count one tool change of the print.
    void account_toolchange();

    /// [Marlin thread only] If the bin is full during a print, either pause to have it emptied or
    /// just warn, per the auto-pause setting. Reacts once per filling, and not to a bin that was
    /// full already when the print started; call it only where the gcode stream may be held.
    void react_if_full();

    /// [Marlin thread only] Park clear of the cleaner, block the gcode stream until the user
    /// confirms the bin is empty, then (mid-print) reheat over the cleaner and return.
    /// \p full also offers Ignore on the prompt (stop checking the bin for the rest of this print).
    void pause_to_empty(bool full);

    /// [Thread-safe] True if this print is likely to overfill the bin (it is full already, or the
    /// current fill + projected_print_fill() exceed capacity). A gcode that carries no toolchange
    /// count (older slicer) is taken as adding nothing.
    bool print_will_overfill() const;

    /// [Thread-safe] Pellets the whole upcoming print is expected to leave in the bin, from its tool
    /// changes and nozzle diameters. std::nullopt if the gcode carries no toolchange count.
    std::optional<float> projected_print_fill() const;

    /// [Thread-safe] Reset the per-print toolchange progress. Called when a print starts.
    void reset_print_progress();

    /// [Thread-safe] Suppress (true) / re-enable (false) the mid-print full check for the current print.
    void set_ignored_for_print(bool ignored);

    /// [Thread-safe] The bin was emptied: reset the persistent pellet counter to zero. Called from
    /// the warning dispatch (marlin thread) when the user confirms.
    void mark_emptied();

    /// [Thread-safe] Pellet capacity of the installed cleaner (standard / extended), per the persisted setting.
    uint32_t capacity() const;
    /// [Thread-safe] Pellets in the bin since it was last emptied (current fill, not an action).
    float fill_level() const;
    /// [Thread-safe] The fill level has reached the capacity.
    bool is_full() const;
    /// [Thread-safe] fill_level() in percent of the capacity, rounded down, can exceed 100.
    uint32_t fill_percent() const;
    /// [Thread-safe] projected_print_fill() in percent of the capacity, rounded up. 0 if the gcode
    /// carries no toolchange count.
    uint32_t projected_print_fill_percent() const;
    /// [Thread-safe] Tool changes still ahead in this print. std::nullopt if the gcode carries no
    /// toolchange count
    std::optional<uint32_t> expected_remaining_toolchanges() const;

private:
    WastebinWatcher() = default;

    void account(float pellets);

    /// Set by the pre-print / mid-print "Ignore": stop checking the bin for the rest of this print.
    std::atomic<bool> ignored_for_print_ = false;
    /// react_if_full() has acted on the bin being full, or the print started with it full.
    std::atomic<bool> full_handled_ = false;
    /// Tool changes done in the current print. Reset at print start.
    std::atomic<uint32_t> toolchanges_this_print_ = 0;
};
