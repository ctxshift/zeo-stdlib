#include <stdlib.h>

int zstd_test_fixture_port(void) {
    const char *value = getenv("ZSTD_HTTP_FIXTURE_PORT");
    return value == NULL ? 0 : atoi(value);
}

int zstd_test_proxy_port(void) {
    const char *value = getenv("ZSTD_HTTP_PROXY_PORT");
    return value == NULL ? 0 : atoi(value);
}

int zstd_test_mtls_port(void) {
    const char *value = getenv("ZSTD_HTTP_MTLS_PORT");
    return value == NULL ? 0 : atoi(value);
}

int zstd_test_host_windows(void) {
#ifdef _WIN32
    return 1;
#else
    return 0;
#endif
}

int zstd_test_identity_length(void) {
    const char *value = getenv("ZSTD_HTTP_CERT_SELECTOR");
    if (value == NULL) return 0;
    int length = 0;
    while (value[length] != 0) length++;
    return length;
}

int zstd_test_identity_byte(int index) {
    const char *value = getenv("ZSTD_HTTP_CERT_SELECTOR");
    if (value == NULL || index < 0) return -1;
    int length = zstd_test_identity_length();
    if (index >= length) return -1;
    return (unsigned char)value[index];
}
