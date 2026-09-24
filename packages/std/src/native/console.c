#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

typedef struct {
    uintptr_t written;
    int32_t code;
} ConsoleWrite;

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
