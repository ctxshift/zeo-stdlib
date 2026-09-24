#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#else
#include <sys/types.h>
#endif

typedef struct { FILE *handle; int32_t code; } NativeOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } NativeIo;
typedef struct { int64_t position; int32_t code; } NativePosition;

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

int32_t zstd_file_close(FILE *file) {
    errno = 0;
    return fclose(file) == 0 ? 0 : (errno ? errno : EIO);
}
