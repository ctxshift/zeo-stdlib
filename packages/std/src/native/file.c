#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#include <wchar.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifndef __wasi__
#include <sys/mman.h>
#endif
#endif

typedef struct { FILE *handle; int32_t code; } NativeOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } NativeIo;
typedef struct { int64_t position; int32_t code; } NativePosition;
typedef struct { uint64_t size; int32_t kind; int32_t code; } NativeStat;

NativeOpen zstd_file_open(uint8_t *path, uintptr_t length, int32_t mode) {
    if (length == 0 || memchr(path, 0, (size_t)length) || mode < 0 || mode > 3)
        return (NativeOpen){NULL, EINVAL};
#ifdef _WIN32
    if (length > INT32_MAX) return (NativeOpen){NULL, EINVAL};
    int wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                         (char *)path, (int)length, NULL, 0);
    if (wide_length == 0) return (NativeOpen){NULL, (int32_t)GetLastError()};
    wchar_t *wide = malloc(((size_t)wide_length + 1) * sizeof(wchar_t));
    if (!wide) return (NativeOpen){NULL, ENOMEM};
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                        (char *)path, (int)length, wide, wide_length);
    wide[wide_length] = 0;
    const wchar_t *modes[] = {L"rb", L"wb", L"ab", L"r+b"};
    errno = 0;
    FILE *file = _wfopen(wide, modes[mode]);
    int code = file ? 0 : errno;
    free(wide);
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
#endif
    return (NativeOpen){file, code != 0 ? code : (file ? 0 : EIO)};
}

NativeIo zstd_file_read(FILE *file, uint8_t *target,
                         uintptr_t offset, uintptr_t length) {
    errno = 0;
    size_t count = fread(target + offset, 1, (size_t)length, file);
    if (ferror(file)) return (NativeIo){(uintptr_t)count, errno ? errno : EIO, 0};
    return (NativeIo){(uintptr_t)count, 0, feof(file) ? 1 : 0};
}

NativeIo zstd_file_write(FILE *file, uint8_t *source, uintptr_t length) {
    errno = 0;
    size_t count = fwrite(source, 1, (size_t)length, file);
    if (count != (size_t)length)
        return (NativeIo){(uintptr_t)count, errno ? errno : EIO, 0};
    return (NativeIo){(uintptr_t)count, 0, 0};
}

NativePosition zstd_file_seek(FILE *file, int64_t offset, int32_t origin) {
    if (origin < 0 || origin > 2) return (NativePosition){0, EINVAL};
    int whence = origin == 0 ? SEEK_SET : (origin == 1 ? SEEK_CUR : SEEK_END);
#ifdef _WIN32
    if (_fseeki64(file, offset, whence) != 0)
        return (NativePosition){0, errno ? errno : EIO};
    int64_t position = _ftelli64(file);
#else
    if (fseeko(file, (off_t)offset, whence) != 0)
        return (NativePosition){0, errno ? errno : EIO};
    off_t position = ftello(file);
#endif
    if (position < 0) return (NativePosition){0, errno ? errno : EIO};
    return (NativePosition){(int64_t)position, 0};
}

int32_t zstd_file_flush(FILE *file) {
    errno = 0;
    return fflush(file) == 0 ? 0 : (errno ? errno : EIO);
}

NativeStat zstd_file_stat(FILE *file) {
    errno = 0;
#ifdef _WIN32
    struct _stat64 info;
    if (_fstat64(_fileno(file), &info) != 0) return (NativeStat){0, 0, errno ? errno : EIO};
    int mode = info.st_mode & _S_IFMT;
    int kind = mode == _S_IFREG ? 1 : mode == _S_IFDIR ? 2 : 3;
#else
    struct stat info;
    if (fstat(fileno(file), &info) != 0) return (NativeStat){0, 0, errno ? errno : EIO};
    int kind = S_ISREG(info.st_mode) ? 1 : S_ISDIR(info.st_mode) ? 2 : 3;
#endif
    return (NativeStat){(uint64_t)info.st_size, kind, 0};
}

int32_t zstd_file_set_len(FILE *file, int64_t length) {
    if (length < 0) return EINVAL;
    int32_t flushed = zstd_file_flush(file);
    if (flushed != 0) return flushed;
#ifdef _WIN32
    int32_t code = _chsize_s(_fileno(file), length);
    if (code != 0) return code;
#else
    if (ftruncate(fileno(file), (off_t)length) != 0) return errno ? errno : EIO;
#endif
    clearerr(file);
    return 0;
}

int32_t zstd_file_close(FILE *file) {
    errno = 0;
    return fclose(file) == 0 ? 0 : (errno ? errno : EIO);
}

#ifndef __wasi__
typedef struct { void *address; uintptr_t size; int32_t code; } NativeReadMap;

static NativeReadMap map_open_file(FILE *file) {
    static const uint8_t empty = 0;
    NativeStat info = zstd_file_stat(file);
    if (info.code != 0) return (NativeReadMap){NULL, 0, info.code};
    if (info.kind != 1) return (NativeReadMap){NULL, 0, EINVAL};
    if (info.size > SIZE_MAX) return (NativeReadMap){NULL, 0, EOVERFLOW};
    if (info.size == 0) return (NativeReadMap){(void *)&empty, 0, 0};
    size_t size = (size_t)info.size;
#ifdef _WIN32
    HANDLE file_handle = (HANDLE)_get_osfhandle(_fileno(file));
    HANDLE mapping = CreateFileMappingW(file_handle, NULL, PAGE_READONLY, 0, 0, NULL);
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
    NativeOpen opened = zstd_file_open(path, length, 0);
    if (opened.code != 0) return (NativeReadMap){NULL, 0, opened.code};
    NativeReadMap mapping = map_open_file(opened.handle);
    fclose(opened.handle);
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
