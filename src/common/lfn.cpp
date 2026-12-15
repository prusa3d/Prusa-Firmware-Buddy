#include "lfn.h"

#include <common/directory.hpp>
#include <common/filepath_operation.h>
#include <buddy/filesystem.hpp>
#include <buddy/filename_defs.hpp>
#include <cstring>
#include <dirent.h>

#include <bsod.h>

extern "C" {

// Inject for tests, which are compiled on systems without them in the header.
size_t strlcpy(char *, const char *, size_t);
size_t strlcat(char *, const char *, size_t);
}

namespace {

template <class C>
void search_file(char *path, C &&callback) {
    /*
     * This is a bit of a hack. It sees the only place we are able to receive
     * the LFN is by iterating through a directory. So we do so and look for
     * the matching file.
     */
    char *last = rindex(path, '/');

    if (!last) {
        // This is weird. We have no slash in the path, this shouldn't happen.
        // So copy it whole just to have something.
        callback(path, nullptr);
        return;
    }

    char *fname = last + 1;
    // For the case where we don't find anything, have a result ready. If we
    // do, we overwrite it later.
    callback(fname, nullptr);

    *last = '\0';
    Directory d { path };
    *last = '/';
    if (!d) {
        return;
    }

    struct dirent *ent;
    while ((ent = d.read())) {
        /*
         * Allow the input some flexibility - both long and short file
         * names and case insensitive (it's FAT, after all).
         */
        if ((strcasecmp(ent->d_name, fname) == 0) || (strcasecmp(ent->lfn, fname) == 0)) {
            callback(fname, ent);
            break;
        }
    }
}

} // namespace

void get_LFN(char *lfn, size_t lfn_size, char *path) {
    if (!filesystem_path_has_short_names(path)) {
        // Single-name filesystem (e.g. littlefs): the name in the path is the
        // long name, no directory scan needed.
        strlcpy(lfn, basename_b(path), lfn_size);
        return;
    }

    search_file(path, [&](char *fname, struct dirent *ent) {
        if (ent != nullptr) {
            strlcpy(lfn, ent->lfn, lfn_size);
        } else {
            strlcpy(lfn, fname, lfn_size);
        }
    });
}

void get_SFN_path(std::span<char> path) {
    if (!filesystem_path_has_short_names(path.data())) {
        // Single-name filesystem: the path is already the canonical (short) path.
        return;
    }

    search_file(path.data(), [&](char *fname, struct dirent *ent) {
        if (ent == nullptr) {
            // Fallback cases (not found / no slash): keep path intact.
            return;
        }
        // fname points into path. Skip if the SFN would not fit; the LFN (which
        // can be shorter than the SFN) is left in place.
        const size_t offset = fname - path.data();
        if (offset + strlen(ent->d_name) + 1 > path.size()) {
            return;
        }
        strcpy(fname, ent->d_name);
    });
}

bool resolve_print_path(char *open_path, std::span<char> sfn_path, char *lfn, size_t lfn_size) {
    if (lfn_size > 0) {
        lfn[0] = '\0';
    }
    if (!sfn_path.empty()) {
        sfn_path[0] = '\0';
    }
    if (open_path == nullptr || lfn_size == 0) {
        return false;
    }

    if (!filesystem_path_has_short_names(open_path)) {
        // Single-name filesystem: the name in the path is the name to open.
        strlcpy(lfn, basename_b(open_path), lfn_size);
        if (!sfn_path.empty() && strlen(open_path) < sfn_path.size()) {
            strlcpy(sfn_path.data(), open_path, sfn_path.size());
        }
        return true;
    }

    char *last = rindex(open_path, '/');
    if (!last) {
        strlcpy(lfn, open_path, lfn_size);
        if (!sfn_path.empty() && strlen(open_path) < sfn_path.size()) {
            strlcpy(sfn_path.data(), open_path, sfn_path.size());
        }
        return false;
    }

    char *fname = last + 1;
    strlcpy(lfn, fname, lfn_size);

    auto write_sfn = [&](const char *sfn_component) {
        if (sfn_path.empty() || sfn_component == nullptr) {
            return;
        }
        const size_t dir_len = static_cast<size_t>(last - open_path);
        const size_t sfn_len = strlen(sfn_component);
        if (dir_len + 1 + sfn_len + 1 > sfn_path.size()) {
            sfn_path[0] = '\0';
            return;
        }
        memcpy(sfn_path.data(), open_path, dir_len);
        sfn_path[dir_len] = '/';
        memcpy(sfn_path.data() + dir_len + 1, sfn_component, sfn_len + 1);
    };

    *last = '\0';
    Directory directory { open_path };
    *last = '/';
    if (!directory) {
        write_sfn(fname);
        return false;
    }

    // readdir reuses one dirent, so the short-name hit is copied out before the next read.
    char saved_dname[filename_defs::filename_buffer_size] = { '\0' };
    char saved_lfn[filename_defs::filename_buffer_size] = { '\0' };
    bool have_sfn = false;

    struct dirent *ent;
    while ((ent = directory.read())) {
        const char *ent_lfn = (ent->lfn != nullptr && ent->lfn[0] != '\0') ? ent->lfn : ent->d_name;
        if (strcasecmp(ent_lfn, fname) == 0) {
            strlcpy(lfn, ent_lfn, lfn_size);
            write_sfn(ent->d_name);
            return true;
        }
        if (!have_sfn && strcasecmp(ent->d_name, fname) == 0) {
            strlcpy(saved_dname, ent->d_name, sizeof(saved_dname));
            strlcpy(saved_lfn, ent_lfn, sizeof(saved_lfn));
            have_sfn = true;
        }
    }

    if (have_sfn) {
        strlcpy(lfn, saved_lfn[0] != '\0' ? saved_lfn : saved_dname, lfn_size);
        write_sfn(saved_dname);
        return true;
    }

    write_sfn(fname);
    return false;
}

void get_SFN_path_copy(const char *lfn, char *sfn_out, size_t size) {
    if (!filesystem_path_has_short_names(lfn)) {
        // Single-name filesystem: the canonical path is the path itself.
        strlcpy(sfn_out, lfn, size);
        return;
    }

    const char *last = rindex(lfn, '/');

    debug_assert(last);
    if (!last) {
        strlcpy(sfn_out, lfn, size);
        return;
    }

    // Copy path witout the name to sfn
    size_t len = last - lfn + 1;
    if (size <= len) {
        // This obviously won't fit, but d it anyway to have all the
        // error case do the same, it will still be valid string
        strlcpy(sfn_out, lfn, size);
        return;
    }
    strncpy(sfn_out, lfn, len);

    sfn_out[len] = '\0';

    const char *fname = last + 1;
    Directory d { sfn_out };
    if (!d) {
        strlcpy(sfn_out, lfn, size);
        return;
    }

    struct dirent *ent;
    while ((ent = d.read())) {
        /*
         * Allow the input some flexibility - both long and short file
         * names and case insensitive (it's FAT, after all).
         */
        if ((strcasecmp(ent->d_name, fname) == 0) || (strcasecmp(ent->lfn, fname) == 0)) {
            if (strlcat(sfn_out, ent->d_name, size) >= size) {
                sfn_out[0] = '\0';
            }
            break;
        }
    }

    // The lfn does not end with '/' (is a file) and we did not find it,
    // if we did not do this, we would return the path to parent dir instead,
    // which is wrong.
    if (*fname != '\0' && !ent) {
        strlcpy(sfn_out, lfn, size);
    }
}
