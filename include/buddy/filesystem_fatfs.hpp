#pragma once

#include <stdio.h>
#include "ff.h"

int filesystem_fatfs_init();

FIL *filesystem_fastfs_get_underlying_struct(FILE *file);
