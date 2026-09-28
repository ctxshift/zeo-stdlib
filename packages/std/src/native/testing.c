#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "uv.h"
#include <stdint.h>
#include <string.h>

typedef struct { uintptr_t count; int32_t code; } NativeFixtureCreate;

static int remove_fixture(const char *path, int kind) {
    uv_fs_t request;
    int code = kind == 1
        ? uv_fs_unlink(NULL, &request, path, NULL)
        : uv_fs_rmdir(NULL, &request, path, NULL);
    uv_fs_req_cleanup(&request);
    return code;
}

NativeFixtureCreate zstd_testing_create(int32_t kind, uint8_t *target, uintptr_t capacity) {
    if ((kind != 1 && kind != 2) || !target) return (NativeFixtureCreate){0, UV_EINVAL};
    char path[4096];
    size_t length = sizeof(path) - sizeof("/zeo-XXXXXX");
    int code = uv_os_tmpdir(path, &length);
    if (code < 0) return (NativeFixtureCreate){0, code};
    size_t required = length + sizeof("/zeo-XXXXXX") - 1;
    if (required >= sizeof(path) || required > capacity)
        return (NativeFixtureCreate){(uintptr_t)required, UV_ENOBUFS};
    memcpy(path + length, "/zeo-XXXXXX", sizeof("/zeo-XXXXXX"));
    uv_fs_t request;
    code = kind == 1 ? uv_fs_mkstemp(NULL, &request, path, NULL)
                     : uv_fs_mkdtemp(NULL, &request, path, NULL);
    if (code < 0) {
        uv_fs_req_cleanup(&request);
        return (NativeFixtureCreate){0, code};
    }
    const char *created = uv_fs_get_path(&request);
    size_t created_length = created ? strlen(created) : sizeof(path);
    if (kind == 1) {
        uv_fs_t close_request;
        int close_code = uv_fs_close(NULL, &close_request, code, NULL);
        uv_fs_req_cleanup(&close_request);
        if (close_code < 0) {
            if (created) remove_fixture(created, kind);
            uv_fs_req_cleanup(&request);
            return (NativeFixtureCreate){0, close_code};
        }
    }
    if (created_length >= sizeof(path) || created_length > capacity) {
        if (created) remove_fixture(created, kind);
        uv_fs_req_cleanup(&request);
        return (NativeFixtureCreate){(uintptr_t)created_length, UV_ENOBUFS};
    }
    memcpy(target, created, created_length);
    uv_fs_req_cleanup(&request);
    return (NativeFixtureCreate){(uintptr_t)created_length, 0};
}

int32_t zstd_testing_release(const uint8_t *source, uintptr_t length, int32_t kind) {
    if (!source || length == 0 || length >= 4096 || (kind != 1 && kind != 2)) return UV_EINVAL;
    char path[4096];
    memcpy(path, source, length);
    path[length] = 0;
    return remove_fixture(path, kind);
}
