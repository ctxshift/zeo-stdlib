#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { uint64_t size; int32_t kind; int32_t code; } NativeStat;
typedef struct { void *handle; int32_t code; } NativeDirectoryOpen;
typedef struct { uintptr_t count; int32_t kind; int32_t code; } NativeDirectoryEntry;

typedef struct { DIR *dir; struct dirent *pending; } Directory;

static char *copy_path(const uint8_t *path, uintptr_t length, int32_t *code) {
    if (!path || !length || length >= 4096 || memchr(path, 0, (size_t)length)) {
        *code = EINVAL;
        return NULL;
    }
    char *name = malloc((size_t)length + 1);
    if (!name) { *code = ENOMEM; return NULL; }
    memcpy(name, path, (size_t)length);
    name[length] = 0;
    return name;
}

NativeStat zstd_fs_stat(const uint8_t *path, uintptr_t length) {
    int32_t code = 0;
    char *name = copy_path(path, length, &code);
    if (!name) return (NativeStat){0, 0, code};
    struct stat info;
    int result = stat(name, &info);
    code = result == 0 ? 0 : errno;
    free(name);
    if (code) return (NativeStat){0, 0, code};
    int kind = S_ISDIR(info.st_mode) ? 2 : S_ISREG(info.st_mode) ? 1 : 3;
    return (NativeStat){(uint64_t)info.st_size, kind, 0};
}

static int32_t one_path(const uint8_t *path, uintptr_t length, int operation) {
    int32_t code = 0;
    char *name = copy_path(path, length, &code);
    if (!name) return code;
    int result = operation == 1 ? mkdir(name, 0777) :
                 operation == 2 ? rmdir(name) : unlink(name);
    code = result == 0 ? 0 : errno;
    free(name);
    return code;
}

int32_t zstd_fs_create_directory(const uint8_t *path, uintptr_t length) {
    return one_path(path, length, 1);
}
int32_t zstd_fs_remove_directory(const uint8_t *path, uintptr_t length) {
    return one_path(path, length, 2);
}
int32_t zstd_fs_remove_file(const uint8_t *path, uintptr_t length) {
    return one_path(path, length, 3);
}

int32_t zstd_fs_rename(const uint8_t *from, uintptr_t from_length,
                       const uint8_t *to, uintptr_t to_length) {
    int32_t code = 0;
    char *old_name = copy_path(from, from_length, &code);
    if (!old_name) return code;
    char *new_name = copy_path(to, to_length, &code);
    if (!new_name) { free(old_name); return code; }
    int result = rename(old_name, new_name);
    code = result == 0 ? 0 : errno;
    free(old_name);
    free(new_name);
    return code;
}

NativeDirectoryOpen zstd_fs_open_directory(const uint8_t *path, uintptr_t length) {
    int32_t code = 0;
    char *name = copy_path(path, length, &code);
    if (!name) return (NativeDirectoryOpen){NULL, code};
    DIR *dir = opendir(name);
    code = dir ? 0 : errno;
    free(name);
    if (!dir) return (NativeDirectoryOpen){NULL, code};
    Directory *directory = calloc(1, sizeof(*directory));
    if (!directory) { closedir(dir); return (NativeDirectoryOpen){NULL, ENOMEM}; }
    directory->dir = dir;
    return (NativeDirectoryOpen){directory, 0};
}

NativeDirectoryEntry zstd_fs_next_directory(void *handle, uint8_t *target,
                                             uintptr_t capacity) {
    Directory *directory = handle;
    if (!directory || !target) return (NativeDirectoryEntry){0, 0, EINVAL};
    if (!directory->pending) {
        do {
            errno = 0;
            directory->pending = readdir(directory->dir);
        } while (directory->pending &&
                 (!strcmp(directory->pending->d_name, ".") ||
                  !strcmp(directory->pending->d_name, "..")));
        if (!directory->pending)
            return (NativeDirectoryEntry){0, 0, errno ? -errno : 1};
    }
    size_t length = strlen(directory->pending->d_name);
    if (length > capacity) return (NativeDirectoryEntry){(uintptr_t)length, 0, 2};
    memcpy(target, directory->pending->d_name, length);
    directory->pending = NULL;
    return (NativeDirectoryEntry){(uintptr_t)length, 3, 0};
}

void zstd_fs_close_directory(void *handle) {
    Directory *directory = handle;
    if (!directory) return;
    closedir(directory->dir);
    free(directory);
}
