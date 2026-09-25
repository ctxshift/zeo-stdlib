#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "uv.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct { uint64_t size; int32_t kind; int32_t code; } NativeStat;
typedef struct { void *handle; int32_t code; } NativeDirectoryOpen;
typedef struct { uintptr_t count; int32_t kind; int32_t code; } NativeDirectoryEntry;

typedef struct {
    uv_fs_t request;
    uv_dirent_t pending;
    int has_pending;
} Directory;

static int valid_path(const uint8_t *path, uintptr_t length) {
    return path && length && length < 4096 && !memchr(path, 0, (size_t)length);
}

static char *copy_path(const uint8_t *path, uintptr_t length) {
    if (!valid_path(path, length)) return NULL;
    char *name = malloc((size_t)length + 1);
    if (!name) return NULL;
    memcpy(name, path, (size_t)length);
    name[length] = 0;
    return name;
}

NativeStat zstd_fs_stat(const uint8_t *path, uintptr_t length) {
    char *name = copy_path(path, length);
    if (!name) return (NativeStat){0, 0, UV_EINVAL};
    uv_fs_t request;
    int code = uv_fs_stat(NULL, &request, name, NULL);
    free(name);
    if (code < 0) { uv_fs_req_cleanup(&request); return (NativeStat){0, 0, code}; }
    const uv_stat_t *info = uv_fs_get_statbuf(&request);
#ifdef _WIN32
    int kind = (info->st_mode & _S_IFDIR) ? 2 : ((info->st_mode & _S_IFREG) ? 1 : 3);
#else
    int kind = S_ISDIR(info->st_mode) ? 2 : (S_ISREG(info->st_mode) ? 1 : 3);
#endif
    NativeStat result = {(uint64_t)info->st_size, kind, 0};
    uv_fs_req_cleanup(&request);
    return result;
}

static int32_t one_path(const uint8_t *path, uintptr_t length, int operation) {
    char *name = copy_path(path, length);
    if (!name) return UV_EINVAL;
    uv_fs_t request;
    int code;
    if (operation == 1) code = uv_fs_mkdir(NULL, &request, name, 0777, NULL);
    else if (operation == 2) code = uv_fs_rmdir(NULL, &request, name, NULL);
    else code = uv_fs_unlink(NULL, &request, name, NULL);
    uv_fs_req_cleanup(&request);
    free(name);
    return code;
}

int32_t zstd_fs_create_directory(const uint8_t *path, uintptr_t length) { return one_path(path, length, 1); }
int32_t zstd_fs_remove_directory(const uint8_t *path, uintptr_t length) { return one_path(path, length, 2); }
int32_t zstd_fs_remove_file(const uint8_t *path, uintptr_t length) { return one_path(path, length, 3); }

int32_t zstd_fs_rename(const uint8_t *from, uintptr_t from_length,
                       const uint8_t *to, uintptr_t to_length) {
    char *old_name = copy_path(from, from_length);
    char *new_name = copy_path(to, to_length);
    if (!old_name || !new_name) { free(old_name); free(new_name); return UV_EINVAL; }
    uv_fs_t request;
    int code = uv_fs_rename(NULL, &request, old_name, new_name, NULL);
    uv_fs_req_cleanup(&request);
    free(old_name);
    free(new_name);
    return code;
}

NativeDirectoryOpen zstd_fs_open_directory(const uint8_t *path, uintptr_t length) {
    char *name = copy_path(path, length);
    if (!name) return (NativeDirectoryOpen){NULL, UV_EINVAL};
    Directory *directory = calloc(1, sizeof(*directory));
    if (!directory) { free(name); return (NativeDirectoryOpen){NULL, UV_ENOMEM}; }
    int code = uv_fs_scandir(NULL, &directory->request, name, 0, NULL);
    free(name);
    if (code < 0) {
        uv_fs_req_cleanup(&directory->request);
        free(directory);
        return (NativeDirectoryOpen){NULL, code};
    }
    return (NativeDirectoryOpen){directory, 0};
}

NativeDirectoryEntry zstd_fs_next_directory(void *handle, uint8_t *target, uintptr_t capacity) {
    Directory *directory = handle;
    if (!directory || !target) return (NativeDirectoryEntry){0, 0, UV_EINVAL};
    if (!directory->has_pending) {
        int code = uv_fs_scandir_next(&directory->request, &directory->pending);
        if (code == UV_EOF) return (NativeDirectoryEntry){0, 0, 1};
        if (code < 0) return (NativeDirectoryEntry){0, 0, code};
        directory->has_pending = 1;
    }
    size_t length = strlen(directory->pending.name);
    if (length > capacity) return (NativeDirectoryEntry){(uintptr_t)length, 0, 2};
    memcpy(target, directory->pending.name, length);
    int kind = directory->pending.type == UV_DIRENT_DIR ? 2 :
               (directory->pending.type == UV_DIRENT_FILE ? 1 : 3);
    directory->has_pending = 0;
    return (NativeDirectoryEntry){(uintptr_t)length, kind, 0};
}

void zstd_fs_close_directory(void *handle) {
    Directory *directory = handle;
    if (!directory) return;
    uv_fs_req_cleanup(&directory->request);
    free(directory);
}
