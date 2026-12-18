#include <errno.h>
#include <limits.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <stdio.h>
#include <unistd.h>
#endif
#ifdef __wasi__
#include <wasi/__generated_wasip3.h>
#endif

typedef struct {
    uintptr_t written;
    int32_t code;
} ConsoleWrite;

typedef struct {
    uintptr_t count;
    int32_t code;
} ConsoleRead;

int32_t zstd_console_is_tty(int32_t stream) {
#ifdef _WIN32
    HANDLE handle = GetStdHandle(stream == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    DWORD mode;
    return handle && handle != INVALID_HANDLE_VALUE && GetConsoleMode(handle, &mode);
#elif defined(__wasi__)
    terminal_output_own_terminal_output_t terminal;
    bool present = stream == 2 ? terminal_stderr_get_terminal_stderr(&terminal)
                              : terminal_stdout_get_terminal_stdout(&terminal);
    if (present) terminal_output_terminal_output_drop_own(terminal);
    return present;
#else
    return isatty(stream == 2 ? STDERR_FILENO : STDOUT_FILENO) != 0;
#endif
}

ConsoleRead zstd_console_read(uint8_t *bytes, uintptr_t length) {
    if (length == 0) return (ConsoleRead){ 0, 0 };
    if (length > INT_MAX) length = INT_MAX;
#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (!input || input == INVALID_HANDLE_VALUE) return (ConsoleRead){ 0, ERROR_INVALID_HANDLE };
    DWORD count = 0;
    if (!ReadFile(input, bytes, (DWORD)length, &count, NULL)) {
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
#ifdef _WIN32
    HANDLE output = GetStdHandle(stream == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    if (!output || output == INVALID_HANDLE_VALUE) return (ConsoleWrite){ 0, ERROR_INVALID_HANDLE };
    uintptr_t written = 0;
    while (written < length) {
        uintptr_t remaining = length - written;
        DWORD request = remaining > MAXDWORD ? MAXDWORD : (DWORD)remaining;
        DWORD count = 0;
        if (!WriteFile(output, bytes + written, request, &count, NULL)) {
            return (ConsoleWrite){ written + count, (int32_t)GetLastError() };
        }
        if (count == 0) return (ConsoleWrite){ written, ERROR_WRITE_FAULT };
        written += count;
    }
    return (ConsoleWrite){ written, 0 };
#else
    FILE *output = stream == 2 ? stderr : stdout;
    errno = 0;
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
#endif
}
