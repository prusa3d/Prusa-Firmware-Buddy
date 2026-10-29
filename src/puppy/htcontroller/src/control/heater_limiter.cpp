#include "heater_limiter.hpp"

#include <algorithm>

void HeaterLimiter::update(uint16_t requested, uint16_t ran_at, int32_t measured_mw, bool have_measurement,
    bool faulted) {
    verify();
    if (requested == 0 || faulted) {
        reset_to_soft_start();
        return;
    }

    // Solving needs a real measurement at a real duty. Without one, hold rather than guess upward -- upward is the
    // only direction that can hurt.
    if (!have_measurement || ran_at == 0) {
        return;
    }

    // Commanded but drawing nothing: the load is GONE, not light -- a thermal cutout that opens and recloses by
    // itself onto an element cooled back toward its resistance minimum. Holding the ceiling solved for the load that
    // just vanished would put a full window of stale duty into a much lower resistance.
    if (measured_mw < config_.load_present_mw) {
        reset_to_soft_start();
        return;
    }

    const uint32_t target = std::min<uint32_t>(
        (static_cast<uint32_t>(ran_at) * config_.budget_mw) / static_cast<uint32_t>(measured_mw), PERMILLE_MAX);

    const uint32_t limit = limit_.value();
    if (target < limit) {
        // A big cut is a real excursion: take it in full. A small one is mostly measurement noise, so damp it.
        const uint32_t hard = (limit * config_.hard_cut_pct) / 100U;
        if (target < hard) {
            limit_.set(static_cast<uint16_t>(target));
        } else {
            const uint32_t step = ((limit - target) * config_.gain_num) / config_.gain_den;
            limit_.set(static_cast<uint16_t>(limit - step));
        }
    } else {
        const uint32_t rise = ((target - limit) * config_.gain_num) / config_.gain_den;
        const uint32_t damped = limit + rise;
        const uint32_t stepped = limit + config_.slew;
        limit_.set(static_cast<uint16_t>(std::min(damped, stepped)));
    }
}
