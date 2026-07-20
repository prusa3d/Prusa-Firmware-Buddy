#include "gcode_upload.h"
#include "handler.h"
#include "splice.h"
#include "../../src/common/filename_type.hpp"
#include "../wui_api.h"

#include <buddy/filesystem.hpp>
#include <common/filepath_operation.h>
#include <common/stat_retry.hpp>
#include <path_utils.h>
#include <transfers/files.hpp>
#include <buddy/storage.hpp>
#include <transfers/changed_path.hpp>

#include <sys/stat.h>
#include <cstring>
#include <span>
#include <unistd.h>
#include <bsod/bsod.h>
#include <logging/log.hpp>

LOG_COMPONENT_REF(transfers);

extern "C" {

// Inject for tests, which are compiled on systems without it in the header.
size_t strlcpy(char *, const char *, size_t);
}

namespace nhttp::printer {

using handler::Continue;
using handler::RequestParser;
using handler::StatusPage;
using handler::Step;
using http::Status;
using splice::Result;
using std::array;
using std::make_tuple;
using std::move;
using std::nullopt;
using std::optional;
using std::string_view;
using std::tuple;
using transfers::ChangedPath;
using transfers::Monitor;
using transfers::next_transfer_idx;
using transfers::PartialFile;
using transfers::transfer_name;

using Type = ChangedPath::Type;
using Incident = ChangedPath::Incident;

GcodeUpload::GcodeUpload(PutParams &&uploader, Monitor::Slot &&slot, bool json_errors, size_t length, size_t upload_idx, PartialFile::Ptr &&file, UploadedNotify *uploaded)
    : upload(move(uploader))
    , monitor_slot(move(slot))
    , uploaded_notify(uploaded)
    , size_rest(length)
    , json_errors(json_errors)
    , cleanup_temp_file(true)
    , tmp_upload_file(move(file))
    , file_idx(upload_idx)
    , filename_checked(false) {
}

GcodeUpload::GcodeUpload(GcodeUpload &&other)
    : upload(move(other.upload))
    , monitor_slot(move(other.monitor_slot))
    , uploaded_notify(other.uploaded_notify)
    , size_rest(other.size_rest)
    , json_errors(other.json_errors)
    , cleanup_temp_file(other.cleanup_temp_file)
    , tmp_upload_file(move(other.tmp_upload_file))
    , file_idx(other.file_idx)
    , filename_checked(other.filename_checked) {
    // The ownership of the temp file is passed to the new instance.
    other.cleanup_temp_file = false;
}

GcodeUpload &GcodeUpload::operator=(GcodeUpload &&other) {
    upload = move(other.upload);
    uploaded_notify = other.uploaded_notify;
    size_rest = other.size_rest;
    json_errors = other.json_errors;

    cleanup_temp_file = other.cleanup_temp_file;
    // The ownership of the temp file is passed to the new instance.
    other.cleanup_temp_file = false;

    tmp_upload_file = move(other.tmp_upload_file);
    file_idx = other.file_idx;
    filename_checked = other.filename_checked;

    return *this;
}

GcodeUpload::~GcodeUpload() {
    if (cleanup_temp_file) {
        // This is area is entered in the last instance in a move chain. Note
        // that even in that case, the tmp_upload_file may be null (already
        // closed, before attempt to rename it) and the temp file to remove not
        // exist (because it got moved).
        //
        // This code is mostly responsible for cleanup during failure cases
        // (the success case being the above).
        //
        // We still perform the attempt to remove it even in case the file is
        // already closed (and therefore nullptr) because there _is_ a failure
        // case where we closed the file before renaming and failed to rename.
        // Even in that case we want to remove the temp file.
        tmp_upload_file.reset();
        const auto fname = transfer_name(file_idx, upload.filepath.data());
        remove(fname.begin());
    } else {
        // Leftover open file in moved object :-O
        debug_assert(tmp_upload_file.get() == nullptr);
    }
}

GcodeUpload::UploadResult GcodeUpload::start(const RequestParser &parser, UploadedNotify *uploaded, bool json_errors, PutParams &&uploadParams) {
    // Note: authentication already checked by the caller.
    // Note: We return errors with connection-close because we don't know if the client sent part of the data.

    // One day we may want to support chunked and connection-close, but we are not there yet.
    if (!parser.content_length.has_value()) {
        return StatusPage(Status::LengthRequired, StatusPage::CloseHandling::ErrorClose, json_errors);
    }

    if (parser.content_length.value() == 0) {
        // Somehow, we never get our ::step called later on due to that. We
        // could hack around it, but supporting 0-sized files seems like a
        // niche thing to spend the time on. At least report it doesn't work
        // instead of getting into some weird transfer-stuck state that never
        // goes away.
        return StatusPage(Status::NotImplemented, parser, "0-sized files aren't implemented");
    }

    const char *path = uploadParams.filepath.data();

    if (!storage::type(path).has_value()) {
        return StatusPage(Status::NotFound, StatusPage::CloseHandling::ErrorClose, json_errors, nullopt, "Unknown storage");
    }

    auto slot = Monitor::instance.allocate(Monitor::Type::Link, path, *parser.content_length, parser.print_after_upload);
    if (!slot.has_value()) {
        // FIXME: Is this the right status to return? Change would need to be
        //  defined in the API spec first.
        return StatusPage(Status::Conflict, parser, "Another transfer in progress");
    }

    const size_t file_idx = next_transfer_idx();
    const auto fname = transfer_name(file_idx, path);

    auto preallocated = PartialFile::create(fname.begin(), *parser.content_length);
    if (const char **err = get_if<const char *>(&preallocated); err != nullptr) {
        log_error(transfers, "create %s: %s", fname.begin(), *err);
        return StatusPage(Status::InsufficientStorage, StatusPage::CloseHandling::ErrorClose, json_errors, nullopt, *err);
    } else {
        return GcodeUpload(move(uploadParams), move(*slot), json_errors, *parser.content_length, file_idx, move(get<PartialFile::Ptr>(preallocated)), uploaded);
    }
}

namespace {

    std::variant<bool, GcodeUpload::Result> file_dir_exists(const char *path) {
        // path is the full destination path (e.g. /internal/dir/file.gcode)
        char last_dir[filename_defs::path_buffer_size];
        if (strlcpy(last_dir, path, sizeof(last_dir)) >= sizeof(last_dir)) {
            return make_tuple(Status::RequestHeaderFieldsTooLarge, "File name too long");
        }
        dirname(last_dir);
        if (strcmp(last_dir, path) == 0) {
            // no directory component in the path
            return true;
        }

        // The storage root itself always exists (and FatFs can't even stat its
        // root directory).
        const auto storage_type = storage::type(last_dir);
        if (storage_type && strcmp(last_dir, storage::root(*storage_type)) == 0) {
            return true;
        }

        struct stat st;
        if (stat(last_dir, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                return true;
            } else {
                return make_tuple(Status::Conflict, "Conflicting upload path");
            }
        }
        return false;
    }

    template <class F>
    GcodeUpload::Result try_rename(const char *src, std::span<char> fn, bool overwrite, F f) {
        struct stat st = {};
        int stat_result = stat_retry(fn.data(), &st);
        if (stat_result == 0 && S_ISREG(st.st_mode) && overwrite) {
            int result = remove(fn.data());
            if (result == -1) {
                remove(src);
                switch (errno) {
                case EBUSY:
                    return make_tuple(Status::Conflict, "File is busy");
                case EISDIR:
                    // Shouldn't happen due to st_mode already checked?
                    return make_tuple(Status::Conflict, "Is a directory or ongoing transfer");
                default:
                    return make_tuple(Status::InternalServerError, "Unknown error");
                }
            }
        } else if (stat_result == 0 && S_ISDIR(st.st_mode) && overwrite) {
            return make_tuple(Status::Conflict, "Is a directory or ongoing transfer");
        } else if (stat_result == 0) {
            remove(src);
            return make_tuple(Status::Conflict, "File already exists");
        }

        int result = rename(src, fn.data());
        if (result != 0) {
            // Backup errno before calling other things
            int old_errno = errno;
            log_error(transfers, "rename %s -> %s: errno %d", src, fn.data(), old_errno);
            remove(src); // No check - no way to handle errors anyway.
            switch (old_errno) {
            case EISDIR:
                return make_tuple(Status::Conflict, "Is a directory or ongoing transfer");
            case ENOTDIR:
                return make_tuple(Status::NotFound, "Destination directory does not exist");
            default:
                // we already checked for existence of the file, so we guess
                // it is weird file name/forbidden chars that contain (422 Unprocessable Entity).
                return make_tuple(Status::UnprocessableEntity, "Filename contains invalid characters");
            }
        } else {
            return f(fn);
        }
    }

    class PutTransfer final : public splice::Transfer {
    public:
        GcodeUpload::UploadedNotify *uploaded_notify = nullptr;
        PartialFile::Ptr f;
        array<char, filename_defs::path_buffer_size> filepath;
        bool print_after_upload;
        bool overwrite;
        size_t file_idx;

        virtual PartialFile *file() const override {
            return f.get();
        }
        // TODO: alias for the type, probably unify with the GcodeUpload::Result
        virtual optional<tuple<http::Status, const char *>> done() override {
            debug_assert(f != nullptr);
            debug_assert(monitor_slot.has_value());
            bool cleanup_temp_file = true;
            const auto fname = transfer_name(file_idx, filepath.data());
            tuple<http::Status, const char *> error { Status::InternalServerError, "Unknown error" };
            switch (result) {
            case Result::Ok: {
                // create directories if uploading points to non existing one
                if (!make_dirs(filepath.data())) {
                    error = make_tuple(Status::InternalServerError, "Failed to create a folder");
                    goto CLEANUP;
                }
                if (!f->sync()) {
                    error = { Status::InsufficientStorage, "Couldn't sync to file" };
                    goto CLEANUP;
                }

                // Close the file first, otherwise it can't be moved
                f.reset();
                // The temp file is on the same storage as the destination, so
                // rename it straight to its final full path.
                error = try_rename(fname.begin(), std::span(filepath), overwrite, [&](std::span<char> filename) -> GcodeUpload::Result {
                    monitor_slot->done(Monitor::Outcome::Finished);
                    ChangedPath::instance.changed_path(filename.data(), Type::File, Incident::Created);
                    cleanup_temp_file = false;
                    if (uploaded_notify != nullptr) {
                        if (uploaded_notify(filename, print_after_upload)) {
                            return make_tuple(Status::Ok, nullptr);
                        } else {
                            return make_tuple(Status::Conflict, "Can't print right now");
                        }
                    } else {
                        return make_tuple(Status::Ok, nullptr);
                    }
                });
                break;
            }
            case Result::CantWrite:
                error = { Status::InsufficientStorage, "Storage write error or storage full" };
                break;
            case Result::Stopped:
                error = { Status::ServiceTemporarilyUnavailable, "Upload stopped from connect" };
                break;
            case Result::ClosedByClient:
                error = { Status::BadRequest, "Connection closed by client" };
                break;
            case Result::Timeout:
                error = { Status::RequestTimeout, "Connection timeout" };
                break;
            }
        CLEANUP:
            f.reset();
            if (cleanup_temp_file) {
                remove(fname.begin());
            }
            return error;
        }

        virtual tuple<size_t, size_t> write(const uint8_t *in, size_t in_size, uint8_t *out, size_t out_size) override {
            const size_t write_size = std::min(in_size, out_size);
            memcpy(out, in, write_size);
            return make_tuple(write_size, write_size);
        }

        virtual bool progress(size_t len) override {
            debug_assert(monitor_slot.has_value());
            monitor_slot->progress(len);
            return !monitor_slot->is_stopped();
        }
    };

    // TODO: A better place to have this? Or dynamic allocation? Share with the connect uploader?
    PutTransfer put_transfer;
} // namespace

GcodeUpload::Result GcodeUpload::check_filename(const char *filename) const {
    if (!filename_is_printable(filename)) {
        return make_tuple(Status::UnsupportedMediaType, "Not a GCODE");
    }

    // Note: If the directory we want to upload to doesn't exist,
    // we assume the filename is OK. If it is not OK for any reason
    // (weird chars in filename or whatever), we just fail at the end of the download
    // which is still fine. Alternativelly we would have to create all those dirs
    // and then delete them, we don't want to do that for simplicity and performance.
    if (auto result = file_dir_exists(filename); holds_alternative<bool>(result)) {
        if (!get<bool>(result)) {
            return make_tuple(Status::Ok, nullptr);
        }
    } else {
        return get<GcodeUpload::Result>(result);
    }

    if (upload.overwrite) {
        if (wui_is_file_being_printed(filename)) {
            return make_tuple(Status::Conflict, "File is busy");
        } else {
            return make_tuple(Status::Ok, nullptr);
        }
    }
    const auto storage_type = storage::type(filename);
    if (!storage_type) {
        return make_tuple(Status::InternalServerError, "Unknown storage");
    }

    // On a single-name filesystem (littlefs) there are no name encoding
    // quirks for the probe below to catch and it would cost several metadata
    // commits on the NAND; length is the only thing left to check.
    if (!filesystem_path_has_short_names(filename)) {
        if (strlen(basename_b(filename)) > filename_defs::max_filename_length) {
            return make_tuple(Status::RequestHeaderFieldsTooLarge, "File name too long");
        }
        return make_tuple(Status::Ok, nullptr);
    }

    // We try to create and then delete the file. This places an empty file
    // there for a really short while, but it's there anyway ‒ something could
    // detect it. Any better way to check if the file name is fine?
    char check_path[filename_defs::path_buffer_size];
    snprintf(check_path, sizeof(check_path), "%s/check.tmp", storage::root(*storage_type));
    FILE *tmp = fopen(check_path, "wb");
    if (!tmp) {
        return make_tuple(Status::InternalServerError, "Failed to create a check temp file");
    }
    fclose(tmp);
    char dest[filename_defs::path_buffer_size];
    strlcpy(dest, filename, sizeof(dest));
    return try_rename(check_path, std::span(dest), false, [](std::span<const char> fname) -> GcodeUpload::Result {
        remove(fname.data());
        return make_tuple(Status::Ok, nullptr);
    });
}

void GcodeUpload::step(string_view input, bool terminated_by_client, uint8_t *, size_t, Step &out) {
    if (terminated_by_client && size_rest > 0) {
        out = Step { 0, 0, StatusPage(Status::BadRequest, StatusPage::CloseHandling::ErrorClose, json_errors, nullopt, "Truncated body") };
        return;
    }

    const size_t read = std::min(input.size(), size_rest);
    if (monitor_slot.is_stopped()) {
        monitor_slot.done(Monitor::Outcome::Stopped);
        out = Step { 0, 0, StatusPage(Status::ServiceTemporarilyUnavailable, StatusPage::CloseHandling::ErrorClose, json_errors, nullopt, "Upload stopped from connect") };
        return;
    }

    static_cast<void>(input);
    auto filename_error = check_filename(upload.filepath.data());
    if (std::get<0>(filename_error) != Status::Ok) {
        out = Step { read, 0, StatusPage(std::get<0>(filename_error), StatusPage::CloseHandling::ErrorClose, json_errors, nullopt, std::get<1>(filename_error)) };
        return;
    }

    debug_assert(put_transfer.f == nullptr); // No other transfer is happening at the moment.
    put_transfer.f = move(tmp_upload_file);
    tmp_upload_file.reset(); // Does move really set it to nullptr, or is it just a copy?
    put_transfer.set_monitor_slot(move(monitor_slot));
    put_transfer.uploaded_notify = uploaded_notify;
    put_transfer.filepath = upload.filepath;
    put_transfer.print_after_upload = upload.print_after_upload;
    put_transfer.overwrite = upload.overwrite;
    put_transfer.file_idx = file_idx;
    cleanup_temp_file = false;
    out = Step { 0, 0, make_tuple(&put_transfer, size_rest) };
}

} // namespace nhttp::printer
