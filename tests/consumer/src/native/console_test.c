#ifdef _WIN32
#include <windows.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#endif
#include <stdio.h>

void zstd_test_close_stdout(void) {
#ifdef _WIN32
    SetStdHandle(STD_OUTPUT_HANDLE, NULL);
#else
    close(fileno(stdout));
#endif
}
