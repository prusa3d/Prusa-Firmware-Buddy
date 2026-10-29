#pragma once

#include "permille.hpp"

#include <algorithm>
#include <cstdint>
#include <safety/redundant.hpp>

/// Holds the heater on a power budget by re-solving the element's resistance every window.
///
/// Solves the duty directly from the last window's measurement, no PID: within a 50 ms window the load is memoryless
/// (P = D*V^2/R), so if duty D produced P then D*BUDGET/P produces BUDGET. The solution is exact only while R holds
/// between windows; re-solving every window is what tracks a PTC whose gain varies too widely for a fixed-gain loop.
///
/// On this board the limiter is not a refinement. The hardware over-current latch trips below what the element draws
/// cold, so an unlimited cold start does not overshoot a budget -- it latches a fault firmware cannot override, and
/// takes both fans down with it. It is on from reset.
///
/// The ceiling has no source outside this class: it is solved from measurements window by window. So it is kept in
/// a redundant store (safety/redundant.hpp). A flipped high bit would give the heater one window at up to full duty.
/// On a cold element that trips the hardware latch, and heating ends until the board is reset. Copies that disagree
/// re-arm the soft start, and the deadbeat solve climbs back at the slew. The re-arms are counted for the log.
class HeaterLimiter final {
public:
    struct Config {
        uint32_t budget_mw; ///< the power the limiter holds the heater at. No setter, the owner verifies the copy.
        uint32_t worst_case_mw; ///< full duty at the element's MINIMUM resistance; sizes the soft start
        uint16_t slew; ///< max opening step per window; cuts are never rate limited
        uint8_t gain_num;
        uint8_t gain_den;
        uint8_t hard_cut_pct;
        int32_t load_present_mw;

        bool operator==(const Config &) const = default;
    };

    constexpr explicit HeaterLimiter(const Config &config)
        : config_(config) {
        reset_to_soft_start();
    }

    /// Back to the opening duty. The previous ceiling was solved at a different resistance and may be unsafe for a
    /// colder element, so a stop or a fault never holds it.
    constexpr void reset_to_soft_start() { limit_.set(soft_start()); }

    /// Once per control window: the duty asked for, the duty the window ran at and the power it measured.
    void update(uint16_t requested, uint16_t ran_at, int32_t measured_mw, bool have_measurement, bool faulted);

    /// The ceiling, verified on every read, copies that disagree re-arm the soft start first
    [[nodiscard]] uint16_t limit() {
        verify();
        return limit_.value();
    }
    /// How many times the ceiling was re-armed because its two copies disagreed. Should stay 0.
    [[nodiscard]] uint16_t rearms() const { return rearms_; }

    /// Opening duty for a run, scaled budget/worst-case so the first window -- which has no measurement to solve
    /// from -- lands on budget for ANY budget. A fixed value is only ever safe for one.
    [[nodiscard]] constexpr uint16_t soft_start() const {
        const uint32_t d = (config_.budget_mw * PERMILLE_MAX) / config_.worst_case_mw;
        return static_cast<uint16_t>(std::min<uint32_t>(d, PERMILLE_MAX));
    }
    [[nodiscard]] const Config &config() const { return config_; }

private:
    constexpr void verify() {
        if (!limit_.consistent()) {
            ++rearms_;
            reset_to_soft_start();
        }
    }

    Config config_;
    safety::Redundant<uint16_t> limit_;
    uint16_t rearms_ { 0 };
};
