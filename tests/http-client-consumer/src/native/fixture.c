#include <stdlib.h>

int zstd_test_fixture_port(void) {
    const char *value = getenv("ZSTD_HTTP_FIXTURE_PORT");
    return value == NULL ? 0 : atoi(value);
}

int zstd_test_proxy_port(void) {
    const char *value = getenv("ZSTD_HTTP_PROXY_PORT");
    return value == NULL ? 0 : atoi(value);
}
