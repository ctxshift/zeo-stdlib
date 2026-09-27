#include <stdint.h>
#include <stdlib.h>

int32_t zstd_test_wsl_port(void) {
    return getenv("ZEO_TEST_WSL_PORT") != NULL;
}
