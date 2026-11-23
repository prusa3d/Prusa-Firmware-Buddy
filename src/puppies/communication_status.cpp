/// @file
#include <puppies/communication_status.hpp>

namespace buddy::puppies {

CommunicationStatus aggregate_communication_status(std::initializer_list<CommunicationStatus> statuses) {
    bool any_error = false;
    bool all_skipped = true;
    for (auto status : statuses) {
        any_error |= (status == CommunicationStatus::ERROR);
        all_skipped &= (status == CommunicationStatus::SKIPPED);
    }

    return any_error  ? CommunicationStatus::ERROR //
        : all_skipped ? CommunicationStatus::SKIPPED
                      : CommunicationStatus::OK;
}

} // namespace buddy::puppies
