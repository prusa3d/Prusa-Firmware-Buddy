#pragma once

#include <utility>
#include <any>
#include <unordered_map>

#include <feature/openprinttag/tool_tag.hpp>
#include <feature/openprinttag/detail/requests_base.hpp>

namespace buddy::openprinttag {

struct ToolTagFieldHash {
    using hash_type = std::hash<ToolTagField>;
    using is_transparent = void;

    std::size_t operator()(ToolTagField f) const {
        return std::hash<Section>()(f.section) ^ std::hash<Field>()(f.field) ^ std::hash<uint8_t>()(f.tag.tool().to_raw()) ^ std::hash<ToolTag::UIDHash>()(f.tag.uid_hash());
    }
};

using StubData = std::unordered_map<ToolTagField, std::any, ToolTagFieldHash>;
inline thread_local StubData stub_data;
/// Number of write requests issued, including the failing ones
inline thread_local size_t write_count = 0;

/// Fields whose write request fails with the given error instead of storing the value
inline thread_local std::unordered_map<ToolTagField, Request::Error, ToolTagFieldHash> stub_write_errors;

} // namespace buddy::openprinttag
