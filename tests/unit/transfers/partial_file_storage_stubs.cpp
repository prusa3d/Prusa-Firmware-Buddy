/// @file
#include <transfers/partial_file_usb.hpp>
#include <transfers/partial_file_posix.hpp>

using namespace transfers;

// The tests use PartialFile's valid-part bookkeeping only; no storage is ever opened.

PartialFile::Result UsbPartialFile::create(const char *, unique_file_ptr, size_t) {
    return "not implemented";
}

PartialFile::Result UsbPartialFile::open(const char *, unique_file_ptr, State) {
    return "not implemented";
}

PartialFile::Result PosixPartialFile::create(const char *, unique_file_ptr, size_t) {
    return "not implemented";
}

PartialFile::Result PosixPartialFile::open(const char *, unique_file_ptr, State) {
    return "not implemented";
}
