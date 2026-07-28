#include "storage_files.hpp"
#include "../nhttp/headers.h"

#include <buddy/filename_defs.hpp>
#include <buddy/storage.hpp>

#include <cstring>

namespace nhttp::link_content {

using http::Method;
using http::Status;
using std::nullopt;
using std::optional;
using namespace handler;

Selector::Accepted StorageFiles::accept(const RequestParser &parser, handler::Step &out) const {
    if (!storage::type(parser.uri())) {
        return Accepted::NextSelector;
    }

    // Storage content is only for authenticated, don't ever try anything without it.
    if (!parser.check_auth(out)) {
        return Accepted::Accepted;
    }

    char fname[filename_defs::path_buffer_size];
    if (!parser.uri_filename(fname, sizeof(fname))) {
        out.next = StatusPage(Status::NotFound, parser, "This doesn't look like file name");
        return Accepted::Accepted;
    }

    if (parser.method == Method::Get) {
        FILE *f = fopen(fname, "rb");

        if (f != nullptr) {
            /*
             * This can send any file on the storage. But we are
             * protected by the API key and it's the user's files, so
             * that's probably fine.
             */
            out.next = SendFile(f, fname, guess_content_by_ext(fname), parser.can_keep_alive(), parser.accepts_json, parser.if_none_match);
            get<SendFile>(get<ConnectionState>(out.next)).set_attachment(fname);
        } else {
            out.next = StatusPage(Status::NotFound, parser);
        }
    } else {
        out.next = StatusPage(Status::MethodNotAllowed, parser);
    }
    return Accepted::Accepted;
}

const StorageFiles storage_files;

} // namespace nhttp::link_content
