#include "tachometer.hpp"

void Tachometer::on_capture_isr(uint16_t capture, uint32_t now_ms) {
    edges_ = edges_ + 1; // not ++: C++20 deprecates compound operators on volatile

    // The first edge, or an edge after stale_ms, only sets the reference. A longer interval can alias over a wrap.
    if (!have_last_ || static_cast<uint32_t>(now_ms - last_edge_ms_) > config_.stale_ms) {
        have_last_ = true;
        last_capture_ = capture;
        last_edge_ms_ = now_ms;
        return;
    }

    // Unsigned 16-bit subtraction spans one counter wrap with no special case
    const uint16_t delta = static_cast<uint16_t>(capture - last_capture_);
    if (delta < holdoff_ticks_) {
        rejects_ = rejects_ + 1;
        return; // holdoff: deliberately do NOT move the reference
    }

    period_sum_ = period_sum_ + delta;
    period_count_ = period_count_ + 1;
    last_edge_ms_ = now_ms;
    last_capture_ = capture;
}

void Tachometer::update(uint32_t now_ms) {
    const uint32_t sum = period_sum_;
    const uint16_t count = period_count_;
    period_sum_ = 0;
    period_count_ = 0;

    if (count == 0) {
        // No edge this window. A 300 rpm fan edges every 100 ms, so a stop is reported only after stale_ms.
        if (static_cast<uint32_t>(now_ms - last_edge_ms_) > config_.stale_ms) {
            rpm_ = 0;
            have_last_ = false;
        }
        return;
    }

    const uint32_t mean_ticks = sum / count;
    if (mean_ticks == 0) {
        rpm_ = 0;
        return;
    }
    // Grouped so the numerator stays inside 32 bits: 60 x 125 kHz = 7.5e6
    rpm_ = (60UL * config_.tick_hz) / (mean_ticks * config_.pulses_per_rev);
}
