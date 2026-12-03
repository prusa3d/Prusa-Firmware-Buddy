#pragma once

#include <warning_type.hpp>

#include <vector>

namespace marlin_server {

/// Every warning set, in order
inline std::vector<WarningType> shown_warnings;

inline void set_warning(WarningType warning) {
    shown_warnings.push_back(warning);
}

inline void clear_warning(WarningType) {
}

} // namespace marlin_server
