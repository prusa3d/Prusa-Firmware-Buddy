/// @file
#pragma once

#include <initializer_list>

namespace buddy::puppies {

/// Result of one puppy communication step
enum class CommunicationStatus {
    OK,
    ERROR,
    /// Nothing was sent
    SKIPPED,
};

/// Combines the results of several steps: ERROR if any failed, SKIPPED if all were skipped, OK otherwise
CommunicationStatus aggregate_communication_status(std::initializer_list<CommunicationStatus> statuses);

} // namespace buddy::puppies
