/// @file
/// Test replacement of `LwIP/system/arch/cc.h`. A failed LWIP_ASSERT is recorded
/// (file and line of the first one) instead of BSODing, so a regression test can
/// name the exact assert an unpatched stack hits. lwIP continues after the
/// assert; the test only relies on the first recorded hit.
#pragma once

#include <stdint.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

void lwip_test_assert_hook(const char *message, const char *file, int line);

#ifdef __cplusplus
}
#endif

#define LWIP_PLATFORM_DIAG(x) \
    do {                      \
    } while (0)

#define LWIP_PLATFORM_ASSERT(x) lwip_test_assert_hook(x, __FILE__, __LINE__)

// Same semantics as production: log (here: nothing) and run the handler, never fatal.
#define LWIP_ERROR(message, expression, handler) \
    do {                                         \
        if (!(expression)) {                     \
            handler;                             \
        }                                        \
    } while (0)

#define LWIP_RAND() ((u32_t)rand())
