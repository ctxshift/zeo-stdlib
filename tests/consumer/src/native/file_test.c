#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
extern int32_t zstd_file_close(HANDLE file);
#else
#include <unistd.h>
extern int32_t zstd_file_close(FILE *file);
#endif

int zstd_test_remove_fixture(void) { return remove("zeo-file-fixture.tmp"); }

int32_t zstd_test_close_error(void) {
#ifdef _WIN32
    return zstd_file_close(NULL) != 0 ? 0 : 3;
#else
    FILE *file = tmpfile();
    if (!file) return 1;
    if (close(fileno(file)) != 0) { fclose(file); return 2; }
    return zstd_file_close(file) != 0 ? 0 : 3;
#endif
}
