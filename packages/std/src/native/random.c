#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#else
#include <errno.h>
#include <sys/random.h>
#endif

int32_t zstd_random_fill(uint8_t *target, uintptr_t length) {
#ifdef _WIN32
    while (length != 0) {
        ULONG count = length > 0xffffffffu ? 0xffffffffu : (ULONG)length;
        NTSTATUS status = BCryptGenRandom(NULL, target, count,
                                          BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        if (status != 0) return (int32_t)status;
        target += count;
        length -= count;
    }
#else
    while (length != 0) {
        size_t count = length > SIZE_MAX / 2 ? SIZE_MAX / 2 : (size_t)length;
        ssize_t written = getrandom(target, count, 0);
        if (written < 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        if (written == 0) return EIO;
        target += written;
        length -= (uintptr_t)written;
    }
#endif
    return 0;
}
