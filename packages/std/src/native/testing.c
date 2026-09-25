#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "uv.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { void *handle; int32_t code; } NativeFixtureOpen;
typedef struct { uintptr_t count; int32_t code; } NativeFixturePath;
typedef struct { char path[4096]; int kind; } Fixture;

static int remove_fixture(const Fixture *fixture) {
    uv_fs_t request;
    int code = fixture->kind == 1
        ? uv_fs_unlink(NULL, &request, fixture->path, NULL)
        : uv_fs_rmdir(NULL, &request, fixture->path, NULL);
    uv_fs_req_cleanup(&request);
    return code;
}

NativeFixtureOpen zstd_testing_create(int32_t kind) {
    if (kind != 1 && kind != 2) return (NativeFixtureOpen){NULL, UV_EINVAL};
    Fixture *fixture = calloc(1, sizeof(*fixture));
    if (!fixture) return (NativeFixtureOpen){NULL, UV_ENOMEM};
    fixture->kind = kind;
    size_t length = sizeof(fixture->path) - sizeof("/zeo-XXXXXX");
    int code = uv_os_tmpdir(fixture->path, &length);
    if (code < 0 || length + sizeof("/zeo-XXXXXX") > sizeof(fixture->path)) {
        free(fixture);
        return (NativeFixtureOpen){NULL, code < 0 ? code : UV_ENOBUFS};
    }
    memcpy(fixture->path + length, "/zeo-XXXXXX", sizeof("/zeo-XXXXXX"));
    uv_fs_t request;
    code = kind == 1 ? uv_fs_mkstemp(NULL, &request, fixture->path, NULL)
                     : uv_fs_mkdtemp(NULL, &request, fixture->path, NULL);
    if (code < 0) {
        uv_fs_req_cleanup(&request);
        free(fixture);
        return (NativeFixtureOpen){NULL, code};
    }
    const char *created = uv_fs_get_path(&request);
    size_t created_length = created ? strlen(created) : sizeof(fixture->path);
    if (created_length >= sizeof(fixture->path)) {
        uv_fs_req_cleanup(&request);
        free(fixture);
        return (NativeFixtureOpen){NULL, UV_ENOBUFS};
    }
    memmove(fixture->path, created, created_length + 1);
    if (kind == 1) {
        uv_fs_t close_request;
        int close_code = uv_fs_close(NULL, &close_request, code, NULL);
        uv_fs_req_cleanup(&close_request);
        if (close_code < 0) {
            uv_fs_req_cleanup(&request);
            remove_fixture(fixture);
            free(fixture);
            return (NativeFixtureOpen){NULL, close_code};
        }
    }
    uv_fs_req_cleanup(&request);
    return (NativeFixtureOpen){fixture, 0};
}

NativeFixturePath zstd_testing_path(void *handle, uint8_t *target, uintptr_t capacity) {
    if (!handle || !target) return (NativeFixturePath){0, UV_EINVAL};
    Fixture *fixture = handle;
    size_t length = strlen(fixture->path);
    if (length > capacity) return (NativeFixturePath){(uintptr_t)length, 1};
    memcpy(target, fixture->path, length);
    return (NativeFixturePath){(uintptr_t)length, 0};
}

int32_t zstd_testing_release(void *handle) {
    if (!handle) return UV_EINVAL;
    Fixture *fixture = handle;
    int code = remove_fixture(fixture);
    free(fixture);
    return code;
}

void zstd_testing_report(const uint8_t *label, uintptr_t label_length,
                         const uint8_t *value, uintptr_t value_length) {
    fwrite(label, 1, (size_t)label_length, stderr);
    fwrite(value, 1, (size_t)value_length, stderr);
    fputc('\n', stderr);
    fflush(stderr);
}
