#pragma once

#include <common/unique_file_ptr.hpp>

#include <array>
#include <cstdlib>
#include <cstring>
#include <variant>

namespace transfers {

// Length of the temporary file name. Enough for "{storage_root}/<idx>.tmp".
static const size_t TRANSFER_NAME_LEN = 32;

using TransferName = std::array<char, TRANSFER_NAME_LEN>;

/// A path scoped to a storage, e.g. "/internal/.prusa_transfers.txt".
using StoragePath = std::array<char, 48>;

/// Builds "{storage_root}/.prusa_transfers.txt" (the per-storage transfer index).
StoragePath transfer_index_path(const char *storage_root);

/// Allocate a new index for temp transfer files.
///
/// Unique during each boot of the printer, starting at 0.
size_t next_transfer_idx();

/// Converts the index into a temporary file name on the destination's
/// storage, so the finalizing rename stays within one filesystem.
///
/// Eg. transfer_name(42, "/usb/foo/bar.gcode") -> /usb/42.tmp
TransferName transfer_name(size_t idx, const char *destination);

} // namespace transfers
