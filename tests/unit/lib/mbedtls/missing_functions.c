/// @file
#include <stdlib.h>

void *calloc_fallible(size_t nmemb, size_t size) {
    return calloc(nmemb, size);
}

// Entropy is not needed for parsing; the stub only satisfies the linker.
int mbedtls_hardware_poll([[maybe_unused]] void *data, [[maybe_unused]] unsigned char *output, [[maybe_unused]] size_t len, [[maybe_unused]] size_t *olen) {
    return 3;
}
