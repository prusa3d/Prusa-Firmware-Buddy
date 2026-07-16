#pragma once

#include <string.h>

// Filesystems like FAT doesn't distinguish between permissions for user/group/other,
// therefore in the implamentation they always uses all 3 permissions together.
#define IS_IRALL (S_IRUSR | S_IRGRP | S_IROTH) /* read permission, all */
#define IS_IWALL (S_IWUSR | S_IWGRP | S_IWOTH) /* write permission, all */
#define IS_IXALL (S_IXUSR | S_IXGRP | S_IXOTH) /* execute/search permission, all */

#define IS_EMPTY(s) (!s || !s[0])

void filesystem_init();
void init_only_littlefs();

/// True if the path is on a filesystem that keeps a distinct short (8.3, "SFN")
/// and long ("LFN") name per file and matches names case-insensitively — i.e.
/// FAT. Single-name filesystems (littlefs) have one case-sensitive name.
bool filesystem_path_has_short_names(const char *path);

static inline const char *process_path(const char *path, const char *dev_name) {
    unsigned int dev_name_len = strlen(dev_name);
    const char *device_path = path;
    while (*device_path == '/') {
        // Skip leading slashes
        device_path++;
    }
    if (strncmp(device_path, dev_name, dev_name_len) == 0) {
        if (strlen(device_path) == dev_name_len) {
            // Device name is the whole path, return root
            return "/";
        }
        if (device_path[dev_name_len] == '/') {
            // Return full path without device name
            return device_path + dev_name_len;
        }
        // Device name only matched a prefix of a longer component: not a real match
    }
    // Device name not in the path, don't do any change
    return path;
}
