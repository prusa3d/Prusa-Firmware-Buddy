/// @file
/// Stand-in for lwIP's unit-test `lwip_check.h` (which wraps libcheck), so the
/// upstream test helpers compile in Buddy's Catch2 setup. Failures are counted
/// and the first location is remembered; the Catch2 side checks them.
#pragma once

// Upstream's version gets this through libcheck, and the test helpers rely on it.
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/// Only the first failure's location is kept.
void lwip_test_fail_at(const char *file, int line);

#ifdef __cplusplus
}
#endif

#define fail() lwip_test_fail_at(__FILE__, __LINE__)
#define fail_unless(x) \
    do {               \
        if (!(x)) {    \
            fail();    \
        }              \
    } while (0)
#define EXPECT(x) fail_unless(x)
#define EXPECT_RET(x) \
    do {              \
        if (!(x)) {   \
            fail();   \
            return;   \
        }             \
    } while (0)
#define EXPECT_RETX(x, y) \
    do {                  \
        if (!(x)) {       \
            fail();       \
            return y;     \
        }                 \
    } while (0)
#define EXPECT_RETNULL(x) EXPECT_RETX(x, NULL)
