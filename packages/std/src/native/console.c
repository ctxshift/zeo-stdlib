#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

typedef struct {
    uintptr_t written;
    int32_t code;
} ConsoleWrite;

typedef struct {
    uintptr_t count;
    int32_t code;
} ConsoleRead;

ConsoleRead zstd_console_read(uint8_t *bytes, uintptr_t length) {
    if (length == 0) return (ConsoleRead){ 0, 0 };
    if (length > INT_MAX) length = INT_MAX;
#ifdef _WIN32
    int fd = _fileno(stdin);
    if (fd < 0) return (ConsoleRead){ 0, EBADF };
    intptr_t raw = _get_osfhandle(fd);
    if (raw == -1 || raw == -2) return (ConsoleRead){ 0, EBADF };
    DWORD count = 0;
    if (!ReadFile((HANDLE)raw, bytes, (DWORD)length, &count, NULL)) {
        DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF) {
            return (ConsoleRead){ 0, 0 };
        }
        return (ConsoleRead){ 0, error != 0 ? (int32_t)error : EIO };
    }
    return (ConsoleRead){ count, 0 };
#else
    ssize_t count;
    do {
        count = read(STDIN_FILENO, bytes, (size_t)length);
    } while (count < 0 && errno == EINTR);
    if (count < 0) return (ConsoleRead){ 0, errno != 0 ? errno : EIO };
    return (ConsoleRead){ (uintptr_t)count, 0 };
#endif
}

ConsoleWrite zstd_console_write(uint8_t *bytes, uintptr_t length, int32_t stream) {
    FILE *output = stream == 2 ? stderr : stdout;
    errno = 0;
#ifdef _WIN32
    if (_setmode(_fileno(output), _O_BINARY) == -1) {
        int code = errno;
        return (ConsoleWrite){ 0, code != 0 ? code : EIO };
    }
#endif
    size_t written = fwrite(bytes, 1, (size_t)length, output);
    if (written != (size_t)length) {
        int code = errno;
        return (ConsoleWrite){ (uintptr_t)written, code != 0 ? code : EIO };
    }
    if (fflush(output) != 0) {
        int code = errno;
        return (ConsoleWrite){ (uintptr_t)written, code != 0 ? code : EIO };
    }
    return (ConsoleWrite){ (uintptr_t)written, 0 };
}
