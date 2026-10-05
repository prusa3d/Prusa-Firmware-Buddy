#include "thermistor.hpp"

#include <config.hpp>

#include <cmath>

void Thermistor::update() {
    using namespace htcontroller::config;

    raw_ = *raw_source_;

    // Pull-up to 3V3 over NTC-to-ground, so a HIGH reading means a HIGH resistance: an open sensor pins the node at
    // 3V3 and a shorted one at ground. That is the opposite sense from a board with the NTC on top -- backwards,
    // this would report open for a short.
    if (raw_ >= ntc_open_raw) {
        reading_ = Open {};
        return;
    }
    if (raw_ <= ntc_short_raw) {
        reading_ = Shorted {};
        return;
    }

    const float ohms = config_.pullup_ohm * static_cast<float>(raw_) / static_cast<float>(adc_full_scale - raw_);
    const float inv_t = 1.0f / (zero_celsius_kelvin + 25.0f) + logf(ohms / config_.r25_ohm) / config_.beta_k;

    reading_ = Measurement {
        .ohms = static_cast<uint32_t>(ohms),
        .milli_c = static_cast<int32_t>((1.0f / inv_t - zero_celsius_kelvin) * 1000.0f),
    };
}

std::optional<int32_t> Thermistor::milli_celsius() const {
    if (const auto *measurement = std::get_if<Measurement>(&reading_)) {
        return measurement->milli_c;
    }
    return std::nullopt;
}
