#pragma once

#include "permille.hpp"

#include <algorithm>
#include <cstdint>

/// Holds the heater on a power budget by re-solving the element's resistance every window.
///
/// Solves the duty directly from the last window's measurement, no PID: within a 50 ms window the load is memoryless
/// (P = D*V^2/R), so if duty D produced P then D*BUDGET/P produces BUDGET. The solution is exact only while R holds
/// between windows; re-solving every window is what tracks a PTC whose gain varies too widely for a fixed-gain loop.
///
/// On this board the limiter is not a refinement. The hardware over-current latch trips below what the element draws
/// cold, so an unlimited cold start does not overshoot a budget -- it latches a fault firmware cannot override, and
/// takes both fans down with it. It is on from reset.
class HeaterLimiter final {
public:
    struct Config {
        uint32_t default_budget_mw;
        uint32_t max_budget_mw;
        uint32_t worst_case_mw; ///< full duty at the element's MINIMUM resistance; sizes the soft start
        uint16_t slew; ///< max opening step per window; cuts are never rate limited
        uint8_t gain_num;
        uint8_t gain_den;
        uint8_t hard_cut_pct;
        int32_t load_present_mw;
    };

    constexpr explicit HeaterLimiter(const Config &config)
        : config_(config)
        , budget_mw_(config.default_budget_mw) {
        reset_to_soft_start();
    }

    /// Back to the opening duty. The previous ceiling was solved at a different resistance and may be unsafe for a
    /// colder element, so a stop or a fault never holds it.
    constexpr void reset_to_soft_start() { limit_ = soft_start(); }

    /// Once per control window: the duty asked for, the duty the window ran at and the power it measured.
    void update(uint16_t requested, uint16_t ran_at, int32_t measured_mw, bool have_measurement, bool faulted);

    [[nodiscard]] uint16_t limit() const { return limit_; }
    [[nodiscard]] uint32_t budget_mw() const { return budget_mw_; }
    /// Rejects anything above the configured maximum and keeps the old budget.
    [[nodiscard]] bool set_budget_mw(uint32_t mw);

    /// Opening duty for a run, scaled budget/worst-case so the first window -- which has no measurement to solve
    /// from -- lands on budget for ANY budget. A fixed value is only ever safe for one.
    [[nodiscard]] constexpr uint16_t soft_start() const {
        const uint32_t d = (budget_mw_ * PERMILLE_MAX) / config_.worst_case_mw;
        return static_cast<uint16_t>(std::min<uint32_t>(d, PERMILLE_MAX));
    }

private:
    Config config_;
    uint32_t budget_mw_;
    uint16_t limit_ { 0 };
};
