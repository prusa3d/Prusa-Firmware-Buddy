/// @file
/// Camera register cache — layout tables and RegisterCache bookkeeping.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <freertos/mutex.hpp>
#include <optional>
#include <span>
#include "camera_registers.hpp"

namespace camera {

constexpr uint32_t cache_refresh_interval_ms = 5000; ///< idle between full refresh rounds (steady state)
constexpr uint32_t cache_read_timeout_ms = 200; ///< USB response timeout per entry
constexpr uint32_t cache_retry_delay_ms = 500; ///< retry delay for a single failed entry
constexpr uint8_t cache_max_fail_streak = 3; ///< consecutive failures before full cache invalidation

/// Spec for one cached register group
struct CacheSpec {
    uint16_t address; ///< first register address of the group
    uint8_t count; ///< number of registers in the group
};

/// Cached groups: start register + register count (not bytes).
inline constexpr CacheSpec cache_specs[] = {
    { reg::fingerprint, 20 }, // 40 ASCII chars, 2 chars per register
    { reg::sd_card_status, 1 }, // SdStatus
    { reg::sd_card_space, 6 }, // total_hi, total_lo, free_hi, free_lo, used_hi, used_lo
    { reg::wifi_status, 1 }, // WifiStatus
    { reg::wifi_ip_address, 2 }, // octet12, octet34
    { reg::wifi_mac_address, 3 }, // AABB, CCDD, EEFF
    { reg::eth_status, 1 }, // EthStatus
    { reg::eth_ip_address, 2 }, // octet12, octet34
    { reg::eth_mac_address, 3 }, // AABB, CCDD, EEFF
    { reg::ir_mode, 1 }, // IrMode
    { reg::webrtc, 1 }, // OnOff
    { reg::rtsp, 1 }, // OnOff
    { reg::serial_num, 2 }, // hi_word, lo_word
    { reg::timelapse_mode, 1 }, // 1=off,2=time,3=trigger,4=change_z
    { reg::timelapse_enable, 1 }, // 1=enabled, 0=disabled
};

inline constexpr uint8_t cache_entry_count = sizeof(cache_specs) / sizeof(cache_specs[0]);

/// One entry in the derived cache table — address, count, and offset into data[].
struct CacheEntry {
    uint16_t address; /// first register address of the entry
    uint8_t count; /// number of registers in the entry
    uint8_t offset; /// index into data[]
};

/// Layout is computed at compile time so RegisterCache can size its arrays.
namespace detail {
    consteval uint8_t regs_sum(const CacheSpec *specs, uint8_t n) {
        uint8_t sum = 0;
        for (uint8_t i = 0; i < n; ++i) {
            sum += specs[i].count;
        }
        return sum;
    }

    consteval auto make_entries() {
        std::array<CacheEntry, cache_entry_count> out {};
        uint8_t offset = 0;
        for (uint8_t i = 0; i < cache_entry_count; ++i) {
            out[i] = { cache_specs[i].address, cache_specs[i].count, offset };
            offset += cache_specs[i].count;
        }
        return out;
    }
} // namespace detail

inline constexpr auto cache_entries = detail::make_entries();
inline constexpr uint8_t cache_total_regs = detail::regs_sum(cache_specs, cache_entry_count);

/// Register cache for the camera.
class RegisterCache {
public:
    void invalidate();

    /// Lookup a register group by address and count.
    bool lookup(uint16_t address, std::span<uint16_t> out) const;

    /// Write big-endian register bytes from an FC03 payload and mark that entry valid.
    void store_be(uint8_t entry_idx, const uint8_t *be_data);

    /// Next round-robin entry when due, or nullopt if still waiting.
    std::optional<uint8_t> pick_next_due(uint32_t now) const;

    void on_success(uint8_t entry_idx, uint32_t now);
    void on_fail(uint8_t entry_idx, uint32_t now);

    bool reachable() const;
    void set_reachable(bool v);

    bool refresh_in_progress() const;
    void set_refresh_in_progress(bool v);

    static const CacheEntry &entry(uint8_t entry_idx) { return cache_entries[entry_idx]; }

private:
    void invalidate_unlocked();

    mutable freertos::Mutex mutex_;

    uint16_t data_[cache_total_regs] {};
    std::bitset<cache_entry_count> valid_;
    bool reachable_ { false };
    bool refresh_in_progress_ { false };

    uint32_t due_ms_ { 0 }; ///< next allowed refresh time; 0 = due immediately
    uint8_t next_idx_ { 0 }; ///< round-robin entry to refresh when due
    uint8_t fail_streak_ { 0 }; ///< consecutive refresh failures; reset on success
};

} // namespace camera
