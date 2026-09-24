#ifdef _WIN32
#include <io.h>
#include <stdlib.h>
#include <stdint.h>
static void ignore_invalid_parameter(const wchar_t *expression, const wchar_t *function,
    const wchar_t *file, unsigned int line, uintptr_t reserved) {
    (void)expression;
    (void)function;
    (void)file;
    (void)line;
    (void)reserved;
}
#else
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#endif
#include <stdio.h>

void zstd_test_close_stdout(void) {
#ifdef _WIN32
    _set_invalid_parameter_handler(ignore_invalid_parameter);
    _close(_fileno(stdout));
#else
    close(fileno(stdout));
#endif
}
