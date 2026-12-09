#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "file_native.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifndef __wasi__
#include <sys/mman.h>
#endif
#endif

typedef struct { int64_t position; int32_t code; } NativePosition;
typedef struct { uint64_t size; int32_t kind; int32_t code; } NativeStat;

NativeOpen zstd_file_open(const uint8_t *path, uintptr_t length, int32_t mode) {
    if (length == 0 || memchr(path, 0, (size_t)length) || mode < ZSTD_FILE_READ || mode > ZSTD_FILE_READ_WRITE)
        return (NativeOpen){NULL, EINVAL};
#ifdef _WIN32
    if (length > INT32_MAX) return (NativeOpen){NULL, EINVAL};
    int wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                         (const char *)path, (int)length, NULL, 0);
    if (wide_length == 0) return (NativeOpen){NULL, (int32_t)GetLastError()};
    wchar_t local[MAX_PATH];
    wchar_t *wide = wide_length < MAX_PATH ? local : malloc(((size_t)wide_length + 1) * sizeof(*wide));
    if (!wide) return (NativeOpen){NULL, ENOMEM};
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                            (const char *)path, (int)length, wide, wide_length) != wide_length) {
        DWORD code = GetLastError();
        if (wide != local) free(wide);
        return (NativeOpen){NULL, (int32_t)code};
    }
    wide[wide_length] = 0;
    const DWORD access[] = {GENERIC_READ, GENERIC_WRITE, GENERIC_WRITE, GENERIC_READ | GENERIC_WRITE};
    const DWORD creation[] = {OPEN_EXISTING, CREATE_ALWAYS, OPEN_ALWAYS, OPEN_EXISTING};
    HANDLE file = CreateFileW(wide, access[mode], FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, creation[mode], FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD code = file == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    if (wide != local) free(wide);
    return (NativeOpen){file == INVALID_HANDLE_VALUE ? NULL : file, (int32_t)code};
#else
    char *name = malloc((size_t)length + 1);
    if (!name) return (NativeOpen){NULL, ENOMEM};
    memcpy(name, path, (size_t)length);
    name[length] = 0;
    const char *modes[] = {"rb", "wb", "ab", "r+b"};
    errno = 0;
    FILE *file = fopen(name, modes[mode]);
    int code = file ? 0 : errno;
    free(name);
    return (NativeOpen){file, code != 0 ? code : (file ? 0 : EIO)};
#endif
}

#ifdef _WIN32
NativeIo zstd_file_read(HANDLE file, uint8_t *target, uintptr_t offset, uintptr_t length) {
    if (length == 0) return (NativeIo){0, 0, 0};
    DWORD request = length > MAXDWORD ? MAXDWORD : (DWORD)length;
    DWORD count = 0;
    if (!ReadFile(file, target + offset, request, &count, NULL)) {
        DWORD code = GetLastError();
        if (code == ERROR_HANDLE_EOF || code == ERROR_BROKEN_PIPE) return (NativeIo){0, 0, 1};
        if (code != ERROR_MORE_DATA) return (NativeIo){0, (int32_t)code, 0};
        return (NativeIo){count, 0, 0};
    }
    int32_t eof = count == 0 || (count < request && GetFileType(file) == FILE_TYPE_DISK);
    return (NativeIo){count, 0, eof};
}

NativeIo zstd_file_write(HANDLE file, const uint8_t *source, uintptr_t length, int32_t append) {
    if (length == 0) return (NativeIo){0, 0, 0};
    DWORD request = length > MAXDWORD ? MAXDWORD : (DWORD)length;
    DWORD count = 0;
    // The all-ones offset requests an atomic append even after an explicit seek.
    OVERLAPPED end = {0};
    end.Offset = MAXDWORD;
    end.OffsetHigh = MAXDWORD;
    if (!WriteFile(file, source, request, &count, append ? &end : NULL)) {
        return (NativeIo){count, (int32_t)GetLastError(), 0};
    }
    return (NativeIo){count, 0, 0};
}

NativePosition zstd_file_seek(HANDLE file, int64_t offset, int32_t origin) {
    if (origin < 0 || origin > 2) return (NativePosition){0, EINVAL};
    LARGE_INTEGER distance = {.QuadPart = offset};
    LARGE_INTEGER position;
    if (!SetFilePointerEx(file, distance, &position, (DWORD)origin)) {
        return (NativePosition){0, (int32_t)GetLastError()};
    }
    return (NativePosition){position.QuadPart, 0};
}

int32_t zstd_file_flush(HANDLE file) {
    // The adapter has no buffered writes. Preserve error reporting for invalid handles.
    DWORD flags;
    return GetHandleInformation(file, &flags) ? 0 : (int32_t)GetLastError();
}

NativeStat zstd_file_stat(HANDLE file) {
    SetLastError(0);
    DWORD type = GetFileType(file);
    DWORD code = GetLastError();
    if (type == FILE_TYPE_UNKNOWN && code != 0) return (NativeStat){0, 0, (int32_t)code};
    if (type != FILE_TYPE_DISK) return (NativeStat){0, 3, 0};
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file, &info)) return (NativeStat){0, 0, (int32_t)GetLastError()};
    uint64_t size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    int32_t kind = info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 2 : 1;
    return (NativeStat){size, kind, 0};
}

int32_t zstd_file_set_len(HANDLE file, int64_t length) {
    if (length < 0) return EINVAL;
    LARGE_INTEGER previous;
    if (!SetFilePointerEx(file, (LARGE_INTEGER){.QuadPart = 0}, &previous, FILE_CURRENT) ||
        !SetFilePointerEx(file, (LARGE_INTEGER){.QuadPart = length}, NULL, FILE_BEGIN)) {
        return (int32_t)GetLastError();
    }
    int32_t code = SetEndOfFile(file) ? 0 : (int32_t)GetLastError();
    if (!SetFilePointerEx(file, previous, NULL, FILE_BEGIN) && code == 0) {
        code = (int32_t)GetLastError();
    }
    return code;
}

int32_t zstd_file_close(HANDLE file) {
    return CloseHandle(file) ? 0 : (int32_t)GetLastError();
}

#else
NativeIo zstd_file_read(FILE *file, uint8_t *target,
                         uintptr_t offset, uintptr_t length) {
    errno = 0;
    size_t count = fread(target + offset, 1, (size_t)length, file);
    if (ferror(file)) return (NativeIo){(uintptr_t)count, errno ? errno : EIO, 0};
    return (NativeIo){(uintptr_t)count, 0, feof(file) ? 1 : 0};
}

NativeIo zstd_file_write(FILE *file, const uint8_t *source, uintptr_t length, int32_t append) {
    (void)append;
    errno = 0;
    size_t count = fwrite(source, 1, (size_t)length, file);
    if (count != (size_t)length)
        return (NativeIo){(uintptr_t)count, errno ? errno : EIO, 0};
    return (NativeIo){(uintptr_t)count, 0, 0};
}

NativePosition zstd_file_seek(FILE *file, int64_t offset, int32_t origin) {
    if (origin < 0 || origin > 2) return (NativePosition){0, EINVAL};
    int whence = origin == 0 ? SEEK_SET : (origin == 1 ? SEEK_CUR : SEEK_END);
    if (fseeko(file, (off_t)offset, whence) != 0)
        return (NativePosition){0, errno ? errno : EIO};
    off_t position = ftello(file);
    if (position < 0) return (NativePosition){0, errno ? errno : EIO};
    return (NativePosition){(int64_t)position, 0};
}

int32_t zstd_file_flush(FILE *file) {
    errno = 0;
    return fflush(file) == 0 ? 0 : (errno ? errno : EIO);
}

NativeStat zstd_file_stat(FILE *file) {
    errno = 0;
    struct stat info;
    if (fstat(fileno(file), &info) != 0) return (NativeStat){0, 0, errno ? errno : EIO};
    int kind = S_ISREG(info.st_mode) ? 1 : S_ISDIR(info.st_mode) ? 2 : 3;
    return (NativeStat){(uint64_t)info.st_size, kind, 0};
}

int32_t zstd_file_set_len(FILE *file, int64_t length) {
    if (length < 0) return EINVAL;
    int32_t flushed = zstd_file_flush(file);
    if (flushed != 0) return flushed;
    if (ftruncate(fileno(file), (off_t)length) != 0) return errno ? errno : EIO;
    clearerr(file);
    return 0;
}

int32_t zstd_file_close(FILE *file) {
    errno = 0;
    return fclose(file) == 0 ? 0 : (errno ? errno : EIO);
}
#endif

#ifndef __wasi__
typedef struct { void *address; uintptr_t size; int32_t code; } NativeReadMap;

static NativeReadMap map_open_file(FileHandle file) {
    static const uint8_t empty = 0;
    NativeStat info = zstd_file_stat(file);
    if (info.code != 0) return (NativeReadMap){NULL, 0, info.code};
    if (info.kind != 1) return (NativeReadMap){NULL, 0, EINVAL};
    if (info.size > SIZE_MAX) return (NativeReadMap){NULL, 0, EOVERFLOW};
    if (info.size == 0) return (NativeReadMap){(void *)&empty, 0, 0};
    size_t size = (size_t)info.size;
#ifdef _WIN32
    HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!mapping) return (NativeReadMap){NULL, 0, (int32_t)GetLastError()};
    void *view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, size);
    int32_t code = view ? 0 : (int32_t)GetLastError();
    CloseHandle(mapping);
    if (!view) return (NativeReadMap){NULL, 0, code};
#else
    void *view = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fileno(file), 0);
    if (view == MAP_FAILED) return (NativeReadMap){NULL, 0, errno ? errno : EIO};
#endif
    return (NativeReadMap){view, size, 0};
}

NativeReadMap zstd_file_map_read(uint8_t *path, uintptr_t length) {
    NativeOpen opened = zstd_file_open(path, length, ZSTD_FILE_READ);
    if (opened.code != 0) return (NativeReadMap){NULL, 0, opened.code};
    NativeReadMap mapping = map_open_file(opened.handle);
    zstd_file_close(opened.handle);
    return mapping;
}

int32_t zstd_file_unmap_read(void *address, uintptr_t size) {
    if (size == 0) return 0;
#ifdef _WIN32
    return UnmapViewOfFile(address) ? 0 : (int32_t)GetLastError();
#else
    return munmap(address, size) == 0 ? 0 : (errno ? errno : EIO);
#endif
}
#endif
