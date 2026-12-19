#pragma once

#include <cstdlib>

#ifdef __cplusplus
extern "C" {
#endif //__cplusplus
/**
 * \brief Get the long file name of a given file.
 *
 * Given a full path to a file, this extracts the long file name (the basename
 * only, not the path) and stores it to the provided buffer (the lfn_size is
 * the size of the buffer, and must accomodate space for '\0').
 *
 * Note that the path is _not_ constant and it is temporarily modified in-place
 * (and fixed) later on.
 *
 * This is a "best effort" approach. It never fails, but if there's a failure
 * internally, the short file name from the path might be returned.
 */
void get_LFN(char *lfn, size_t lfn_size, char *path);

/**
 * \brief Get SFN path copied to provided buffer.
 *
 * Same as get_SFN_path, only difference is it is not in place, but rather
 * copied to a new buffer.
 *
 * In case of failure (eg. file not found) we try to copy as much of the LFN as
 * fits into the SFN, if it does not fit, it will be truncated, but still a valid string.
 */
void get_SFN_path_copy(const char *lfn, char *sfn_out, size_t size);

#ifdef __cplusplus
}

    #include <span>

/**
 * \brief Get a SFN path for a given path.
 *
 * Given a full path to a file (either LFN or SFN), converts the last component
 * to SFN in-place. The size of the span is the capacity of the buffer backing
 * `path` (including space for '\0').
 *
 * If the short name would not fit into the buffer, or the file is not found,
 * the path is left unchanged.
 * (Yes, SFN can be _longer_ than LFN in some cases)
 */
void get_SFN_path(std::span<char> path);

/// Split `open_path` into a long basename and an 8.3 path.
///
/// `open_path` is restored before return (it is modified temporarily). Its
/// last component may be a long or a short name. `lfn` receives the long
/// basename. `sfn_path` receives the same path with that component replaced
/// by the 8.3 name, when the result fits.
///
/// A full long-name match wins over a different entry that only shares the
/// short name. A proper prefix of another name does not match. If the short
/// path does not fit, `sfn_path` is empty: a clipped name can select a
/// different file.
///
/// Returns true when a directory entry matched. With no match, `lfn` is the
/// requested basename and `sfn_path` is that path when it fits.
bool resolve_print_path(char *open_path, std::span<char> sfn_path, char *lfn, size_t lfn_size);
#endif
