/// @file
/// Error convention shared by the SPI flash storage drivers (W25xFlash,
/// Mt29fFlash): errors are sticky ints reported via fetch_error(), 0 means
/// no error. Values are HAL status codes except for the constants below.
#pragma once

/// A block failed to erase or program (worn-out or bad block). The littlefs
/// layer treats it as LFS_ERR_CORRUPT and relocates data away from the block.
constexpr int flash_err_bad_block = -1;
