/// @file
#pragma once

#include "partial_file.hpp"

#include <common/gcode/plain_gcode_metadata_limits.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace transfers {

/// Action returned by a download order's step().
enum class DownloadOrderAction {
    Continue,
    RangeJump,
    Finished,
};

/// Downloads the metadata tail of the file first, then the rest from the beginning, so the reader
/// sees the metadata it needs (plain_gcode_metadata) and the print can start before the download ends.
class PlainGcodeDownloadOrder {
    enum class State {
        DownloadingTail,
        DownloadingBody,
    };

    State state;

public:
    /// Smaller files are downloaded sequentially: the reader needs the whole file before it can
    /// start them anyway.
    static constexpr size_t MinimalFileSize = plain_gcode_metadata::head_bytes + plain_gcode_metadata::tail_bytes;

    explicit PlainGcodeDownloadOrder(const PartialFile &file);

    [[nodiscard]] DownloadOrderAction step(const PartialFile &file);

    /// Returns offset from where to continue downloading the file
    [[nodiscard]] size_t get_next_offset(const PartialFile &file) const;
};

class GenericFileDownloadOrder {
public:
    [[nodiscard]] DownloadOrderAction step(const PartialFile &file);

    /// Returns offset from where to continue downloading the file
    [[nodiscard]] size_t get_next_offset(const PartialFile &file) const;
};

using DownloadOrder = std::variant<GenericFileDownloadOrder, PlainGcodeDownloadOrder>;

/// Byte range of the next download request, as sent in an HTTP Range header.
struct DownloadRange {
    /// Always at a PartialFile sector boundary.
    uint32_t start;

    /// Inclusive, as in an HTTP Range header; nullopt means up to the end of the file.
    std::optional<uint32_t> end;
};

/// Next range to request in \p order. It ends where a tail already reaching the end of the file
/// begins, so the download finishes once the gap is filled.
[[nodiscard]] DownloadRange next_download_range(const DownloadOrder &order, const PartialFile &file);

} // namespace transfers
