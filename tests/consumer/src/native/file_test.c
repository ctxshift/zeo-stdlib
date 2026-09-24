#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

extern int32_t zstd_file_close(FILE *file);
int zstd_test_remove_fixture(void) { return remove("zeo-file-fixture.tmp"); }

int32_t zstd_test_close_error(void) {
    FILE *file = tmpfile();
    if (!file) return 1;
#ifdef _WIN32
    HANDLE handle = (HANDLE)_get_osfhandle(_fileno(file));
    if (handle == INVALID_HANDLE_VALUE || !CloseHandle(handle)) { fclose(file); return 2; }
#else
    if (close(fileno(file)) != 0) { fclose(file); return 2; }
#endif
    return zstd_file_close(file) != 0 ? 0 : 3;
}
