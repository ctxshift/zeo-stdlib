#define CURL_STATICLIB
#include "include/curl/curl.h"
#include <stdint.h>

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "userenv.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "normaliz.lib")
#endif

int32_t zstd_http_native_features(void) {
    enum { FEATURE_TLS = 1, FEATURE_HTTP2 = 2, FEATURE_ZLIB = 4 };
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return -1;
    const curl_version_info_data *version = curl_version_info(CURLVERSION_NOW);
    int32_t result = 0;
    if (version != NULL && (version->features & CURL_VERSION_SSL)) result |= FEATURE_TLS;
    if (version != NULL && (version->features & CURL_VERSION_HTTP2)) result |= FEATURE_HTTP2;
    if (version != NULL && version->libz_version != NULL) result |= FEATURE_ZLIB;
    curl_global_cleanup();
    return result;
}
