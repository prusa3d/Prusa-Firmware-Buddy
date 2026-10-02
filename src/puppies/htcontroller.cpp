#include <puppies/htcontroller.hpp>

#include <modbus/server_address.hpp>
#include <mutex>
#include <utility>

namespace buddy::puppies {

namespace {
    using Lock = std::unique_lock<freertos::Mutex>;

    constexpr uint8_t unit = std::to_underlying(modbus::ServerAddress::htcontroller);

    /// Status is only informative for now, no need to poll it hard
    constexpr uint32_t status_max_age_ms = 250;
} // namespace

CommunicationStatus HtController::ping(PuppyModbus &bus) {
    Lock lock(mutex);
    return refresh_input(bus, 0);
}

CommunicationStatus HtController::initial_scan(PuppyModbus &bus) {
    return ping(bus);
}

CommunicationStatus HtController::refresh(PuppyModbus &bus) {
    Lock lock(mutex);
    return refresh_input(bus, status_max_age_ms);
}

CommunicationStatus HtController::refresh_input(PuppyModbus &bus, uint32_t max_age) {
    // Caller holds `mutex`
    const auto result = bus.read(unit, status, max_age);
    switch (result) {
    case CommunicationStatus::OK:
        status_valid = true;
        break;
    case CommunicationStatus::ERROR:
        status_valid = false;
        break;
    case CommunicationStatus::SKIPPED:
        break;
    }
    return result;
}

std::optional<htcontroller::modbus::Status> HtController::get_status() const {
    Lock lock(mutex);
    if (!status_valid) {
        return std::nullopt;
    }
    return status.value;
}

void HtController::set_otp(const OTP_v5 &v) {
    Lock lock(mutex);
    otp = v;
}

OTP_v5 HtController::get_otp() const {
    Lock lock(mutex);
    return otp;
}

HtController htcontroller;

} // namespace buddy::puppies
