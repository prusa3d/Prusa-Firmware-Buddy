#include "camera_cache.hpp"

#include <raii/lock_guard.hpp>

namespace camera {

void RegisterCache::invalidate_unlocked() {
    valid_.reset();
    reachable_ = false;
    due_ms_ = 0;
    next_idx_ = 0;
    fail_streak_ = 0;
}

void RegisterCache::invalidate() {
    LockGuard lock { mutex_ };
    invalidate_unlocked();
}

bool RegisterCache::lookup(uint16_t address, std::span<uint16_t> out) const {
    LockGuard lock { mutex_ };
    for (uint8_t i = 0; i < cache_entry_count; ++i) {
        const auto &e = cache_entries[i];
        if (e.address == address && e.count == out.size() && valid_[i]) {
            for (uint8_t j = 0; j < e.count; ++j) {
                out[j] = data_[e.offset + j];
            }
            return true;
        }
    }
    return false;
}

void RegisterCache::store_be(uint8_t entry_idx, const uint8_t *be_data) {
    LockGuard lock { mutex_ };
    const auto &e = cache_entries[entry_idx];
    for (uint8_t i = 0; i < e.count; ++i) {
        data_[e.offset + i] = (be_data[2 * i] << 8) | be_data[2 * i + 1];
    }
    valid_[entry_idx] = true;
}

std::optional<uint8_t> RegisterCache::pick_next_due(uint32_t now) const {
    LockGuard lock { mutex_ };
    // 0 = due immediately; the signed difference alone would read it as future once now >= 2^31 ms
    if (due_ms_ != 0 && static_cast<int32_t>(now - due_ms_) < 0) {
        return std::nullopt;
    }
    return next_idx_;
}

void RegisterCache::on_success(uint8_t entry_idx, uint32_t now) {
    LockGuard lock { mutex_ };
    fail_streak_ = 0;
    reachable_ = true;

    if (valid_.all()) {
        // Burst the whole table; idle only after wrap (full round done).
        next_idx_ = static_cast<uint8_t>((entry_idx + 1u) % cache_entry_count);
        due_ms_ = (next_idx_ == 0) ? now + cache_refresh_interval_ms : now;
        return;
    }

    for (uint8_t step = 1; step <= cache_entry_count; ++step) {
        const uint8_t i = static_cast<uint8_t>((entry_idx + step) % cache_entry_count);
        if (!valid_[i]) {
            next_idx_ = i;
            due_ms_ = now;
            return;
        }
    }
}

void RegisterCache::on_fail(uint8_t entry_idx, uint32_t now) {
    LockGuard lock { mutex_ };
    fail_streak_++;
    if (fail_streak_ >= cache_max_fail_streak) {
        invalidate_unlocked();
        due_ms_ = now + cache_refresh_interval_ms;
        return;
    }

    valid_[entry_idx] = false;
    next_idx_ = entry_idx;
    due_ms_ = now + cache_retry_delay_ms;
}

bool RegisterCache::reachable() const {
    LockGuard lock { mutex_ };
    return reachable_;
}

void RegisterCache::set_reachable(bool v) {
    LockGuard lock { mutex_ };
    reachable_ = v;
}

bool RegisterCache::refresh_in_progress() const {
    LockGuard lock { mutex_ };
    return refresh_in_progress_;
}

void RegisterCache::set_refresh_in_progress(bool v) {
    LockGuard lock { mutex_ };
    refresh_in_progress_ = v;
}

} // namespace camera
