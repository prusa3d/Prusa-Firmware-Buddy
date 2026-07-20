#include "files.hpp"

#include <atomic>
#include <cstdio>
#include <sys/statvfs.h>
#include <unistd.h>

#include <buddy/storage.hpp>

using std::atomic;
using std::memory_order_relaxed;

namespace transfers {

namespace {

    atomic<size_t> transfer_idx = 0;

} // namespace

StoragePath transfer_index_path(const char *storage_root) {
    StoragePath result = {};
    snprintf(result.begin(), result.size(), "%s/.prusa_transfers.txt", storage_root);
    return result;
}

size_t next_transfer_idx() {
    return transfer_idx.fetch_add(1, memory_order_relaxed);
}

TransferName transfer_name(size_t idx, const char *destination) {
    // The destination storage is validated at upload start, so the USB
    // fallback is defensive only.
    const char *root = storage::root(storage::type(destination).value_or(storage::Type::usb));
    TransferName result = {};
    snprintf(result.begin(), result.size(), "%s/%zu.tmp", root, idx);
    return result;
}

} // namespace transfers
