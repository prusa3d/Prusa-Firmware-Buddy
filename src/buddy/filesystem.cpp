#include <sys/iosupport.h>

#include <buddy/filesystem.hpp>
#include <buddy/filesystem_fatfs.hpp>
#include "filesystem_littlefs.hpp"
#include <buddy/filesystem_root.h>
#include <buddy/filesystem_semihosting.h>
#include <buddy/libsysbase_syscalls.h>
#include <common/sys.hpp>
#include <logging/log.hpp>

LOG_COMPONENT_DEF(FileSystem, logging::Severity::info);

bool filesystem_path_has_short_names(const char *path) {
    return filesystem_fatfs_is_device(FindDevice(path));
}

bool filesystem_is_mounted(const char *path) {
    return FindDevice(path) != -1;
}

uint64_t filesystem_get_free_space(const char *path) {
    const int device = FindDevice(path);
    if (filesystem_fatfs_is_device(device)) {
        return filesystem_fatfs_get_free_space(path);
    }
    if (filesystem_littlefs_is_device(device)) {
        return filesystem_littlefs_get_free_space(device);
    }

    // The device can be unmounted at any time by a USB unplug or the internal
    // storage format/test.
    return 0;
}

void filesystem_set_transfer_active(const char *path, bool active) {
    // FAT has no deferred maintenance; only littlefs devices care.
    filesystem_littlefs_set_transfer_active(FindDevice(path), active);
}

void filesystem_init() {
#if !defined(_RETARGETABLE_LOCKING)
    // #error dead code found by automatic analyses (see BFW-5461)
    libsysbase_syscalls_init();
#endif

    filesystem_fatfs_init();
    filesystem_littlefs_init();

    // if debugger is attached, prepare semihosting fs
    if (sys_debugger_attached()) {
        filesystem_semihosting_init();
    }

    int device = filesystem_root_init();

    if (device != -1) {
        setDefaultDevice(device);
    }
}
void init_only_littlefs() {
#if !defined(_RETARGETABLE_LOCKING)
    // #error dead code found by automatic analyses (see BFW-5461)
    libsysbase_syscalls_init();
#endif

    filesystem_littlefs_init();
    int device = filesystem_root_init();
    if (device != -1) {
        setDefaultDevice(device);
    }
}
