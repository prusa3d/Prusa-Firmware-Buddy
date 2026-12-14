/// @file
/// Hardware-independent decision logic for starting the printer in a room colder than the MINTEMP limits.
/// Kept free of firmware dependencies so that it can be unit-tested on the host.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace buddy::cold_start {

struct Config {
    /// Chamber MINTEMP limit: a reading at or below it is accepted only in a verified cold room
    float chamber_mintemp = 0;

    /// MINTEMP limit of the bed, nozzle and heatbreak
    float heater_mintemp = 5;

    /// Lower limit of the INDX head electronics (board NTC and TPiS ambient temperature)
    float head_mintemp = 10;

    /// A chamber reading at or below this is a disconnected thermistor, no matter what.
    /// The chamber NTC is read with 12 bits: -25 °C is ~100 LSB away from an open input.
    float chamber_sensor_fault_temp = -25;

    /// The bed and the chamber thermistor must agree this well while nothing is heating ...
    float max_idle_spread = 8;

    /// ... for this long, before the agreement counts
    uint32_t min_agreement_s = 10;

    /// How far below the validated idle temperature the chamber may read before we stop trusting it
    float max_chamber_drop = 10;

    /// Nozzle and heatbreak must reach this before the nozzle heater is released
    /// (gives headroom over heater_mintemp so that the regular checks do not trip right away)
    float nozzle_unlock_temp = 10;

    /// The INDX head must reach this before the nozzle heater is released
    float head_unlock_temp = 15;

    /// A requested nozzle heating is held back for this long at most.
    /// After that the heater is released and the regular MINTEMP checks decide.
    uint32_t hold_timeout_s = 30 * 60;
};

struct Inputs {
    uint32_t now_s = 0;
    std::optional<float> chamber; ///< nullopt = no valid data from the extension board
    float bed = 0;
    bool bed_valid = true; ///< false = no bed reading (Core One L: no data from the AC controller)
    std::optional<float> nozzle; ///< nullopt = no reading (INDX: no tool picked)
    std::optional<float> heatbreak; ///< nullopt = no heatbreak sensor
    std::optional<float> head; ///< Coldest sensor of the INDX head electronics, nullopt = no data
    bool head_expected = false; ///< The printer has an INDX head
    bool bed_heating = false; ///< target > 0 or PWM > 0
    bool nozzle_heating = false; ///< The nozzle heater is on or free to switch on (not held back)
    bool nozzle_requested = false; ///< Nozzle heating was requested and is being held back
};

struct Outputs {
    /// Raise ERR_TEMPERATURE_CHAMBER_MINTEMP
    bool chamber_fault = false;

    /// The room is verifiably colder than a MINTEMP limit: the bed may be heated from below BED_MINTEMP
    /// (the open-thermistor floor still applies)
    bool mintemp_relaxed = false;

    /// Keep the nozzle heater off, the hotend is too cold for its sensors to be supervised
    bool nozzle_locked = false;
};

class Logic {
public:
    constexpr Outputs step(const Inputs &in, const Config &cfg = {}) {
        const bool heating = in.bed_heating || in.nozzle_heating;

        // 1) Two independent thermistors agreeing while nothing heats is the evidence that a low reading is
        //    the room, not a broken wire. The chamber is measured by the extension board, the bed by the
        //    mainboard (Core One) or by the AC controller (Core One L, relayed by the extension board).
        //    A later disagreement does not revoke it: after a print the bed stays warm much longer than the air.
        const bool agreeing = !heating && in.bed_valid && in.chamber.has_value() && *in.chamber > cfg.chamber_sensor_fault_temp
            && std::abs(*in.chamber - in.bed) <= cfg.max_idle_spread;
        if (!agreeing) {
            agreeing_since_s_.reset();
        } else if (!agreeing_since_s_.has_value()) {
            agreeing_since_s_ = in.now_s;
        } else if (in.now_s - *agreeing_since_s_ >= cfg.min_agreement_s) {
            validated_ = true;
            idle_temp_ = std::min(*in.chamber, in.bed);
            chamber_idle_temp_ = *in.chamber;
        }

        // Only rooms that are below a MINTEMP limit are treated differently
        const float highest_mintemp = in.head_expected ? std::max(cfg.heater_mintemp, cfg.head_mintemp) : cfg.heater_mintemp;
        const bool cold_room = validated_ && idle_temp_ < highest_mintemp;

        Outputs out;
        out.mintemp_relaxed = cold_room;

        // 2) Chamber
        if (in.chamber.has_value()) {
            const float chamber = *in.chamber;
            if (chamber <= cfg.chamber_sensor_fault_temp) {
                // Disconnected thermistor
                out.chamber_fault = true;

            } else if (chamber <= cfg.chamber_mintemp) {
                // Like the bed and nozzle MINTEMP, only matters once something heats
                const bool plausible = cold_room && chamber >= chamber_idle_temp_ - cfg.max_chamber_drop;
                out.chamber_fault = heating && !plausible;
            }
        }

        // 3) Nozzle heater lock
        // A sensor the printer does not have does not hold the lock
        const auto below = [](const std::optional<float> &temp, float limit) {
            return temp.has_value() && *temp < limit;
        };
        // ... but an INDX head that does not report (yet) is treated as cold: it halts if told to heat below its limit
        const bool head_unknown = in.head_expected && !in.head.has_value();
        const bool hotend_cold = below(in.nozzle, cfg.heater_mintemp) || below(in.heatbreak, cfg.heater_mintemp) || below(in.head, cfg.head_mintemp) || head_unknown;
        const bool head_warm = !head_unknown && !below(in.head, cfg.head_unlock_temp);
        const bool hotend_warm = !below(in.nozzle, cfg.nozzle_unlock_temp) && !below(in.heatbreak, cfg.nozzle_unlock_temp) && head_warm;

        if (!nozzle_locked_ || !in.nozzle_requested) {
            held_since_s_.reset();
        } else if (!held_since_s_.has_value()) {
            held_since_s_ = in.now_s;
        }
        if (held_since_s_.has_value() && (in.now_s - *held_since_s_) >= cfg.hold_timeout_s) {
            hold_expired_ = true;
        } else if (hotend_warm || (!in.nozzle_requested && !in.nozzle_heating)) {
            // The request that ran out of time is over, or everything got warm after all:
            // the next cold hotend (INDX: next tool from the dock) gets the full time again
            hold_expired_ = false;
        }

        if (!cold_room || hotend_warm || hold_expired_) {
            nozzle_locked_ = false;
        } else if (hotend_cold && !in.nozzle_heating) {
            nozzle_locked_ = true;
        }
        out.nozzle_locked = nozzle_locked_;

        return out;
    }

private:
    bool validated_ = false;
    std::optional<uint32_t> agreeing_since_s_;
    float idle_temp_ = 0;
    float chamber_idle_temp_ = 0;
    bool nozzle_locked_ = false;
    std::optional<uint32_t> held_since_s_;
    bool hold_expired_ = false;
};

} // namespace buddy::cold_start
