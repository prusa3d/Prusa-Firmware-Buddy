#pragma once

#include <stdio.h>
#include "ff.h"

int filesystem_fatfs_init();

FIL *filesystem_fastfs_get_underlying_struct(FILE *file);

/// True if `device` (a libsysbase device index) is of the FAT filesystem.
bool filesystem_fatfs_is_device(int device);

/// Free space in bytes on the FAT filesystem holding `path`.
uint64_t filesystem_fatfs_get_free_space(const char *path);
