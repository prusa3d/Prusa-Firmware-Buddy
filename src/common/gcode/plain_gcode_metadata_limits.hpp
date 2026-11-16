/// @file
#pragma once

#include <algorithm>
#include <cstddef>

/// Parts of a plain-text gcode that must be present before the file can be previewed and printed.
namespace plain_gcode_metadata {

/// Leading part holding the metadata, the thumbnails and the first G-codes the info scan reads.
inline constexpr size_t head_bytes = 1024 * 1024;

/// Trailing part searched for metadata comments; multi-tool files have the largest ones.
inline constexpr size_t tail_bytes = 75000;

/// Whether a file of \p file_size can be previewed and printed: its head and its tail are present.
/// A file shorter than either part needs all of it. \p range_valid(start, end) tells whether
/// [start, end) is present; it is only asked about ranges inside the file.
template <class RangeValid>
[[nodiscard]] constexpr bool required_parts_present(size_t file_size, const RangeValid &range_valid) {
    const size_t tail_start = (file_size > tail_bytes) ? (file_size - tail_bytes) : 0;
    return range_valid(0, std::min(head_bytes, file_size)) && range_valid(tail_start, file_size);
}

} // namespace plain_gcode_metadata
