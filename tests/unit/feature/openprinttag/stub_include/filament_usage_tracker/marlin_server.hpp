#pragma once

#include <warning_type.hpp>

#include <vector>

namespace marlin_server {

/// Every warning set, in order
inline std::vector<WarningType> shown_warnings;

inline void set_warning(WarningType warning) {
    shown_warnings.push_back(warning);
}

inline std::vector<WarningType> cleared_warnings;

inline void clear_warning(WarningType warning) {
    cleared_warnings.push_back(warning);
}

} // namespace marlin_server
