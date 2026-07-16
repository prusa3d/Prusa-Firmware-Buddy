#pragma once

#include <stdio.h>
#include "ff.h"

int filesystem_fatfs_init();

FIL *filesystem_fastfs_get_underlying_struct(FILE *file);

/// True if `device` (a libsysbase device index) is of the FAT filesystem.
bool filesystem_fatfs_is_device(int device);
