#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__)
#include <stdlib.h>
#else
#include <errno.h>
#include <sys/random.h>
#endif

typedef struct { uintptr_t count; int32_t code; } NativeFill;

NativeFill zstd_random_fill_once(uint8_t *target, uintptr_t length) {
#ifdef _WIN32
    ULONG count = length > 0xffffffffu ? 0xffffffffu : (ULONG)length;
    NTSTATUS status = BCryptGenRandom(NULL, target, count,
                                      BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return (NativeFill){status == 0 ? count : 0, (int32_t)status};
#elif defined(__APPLE__)
    if (length) arc4random_buf(target, length);
    return (NativeFill){length, 0};
#else
    size_t count = length > SIZE_MAX / 2 ? SIZE_MAX / 2 : (size_t)length;
    ssize_t written = getrandom(target, count, 0);
    if (written < 0) return (NativeFill){0, errno == EINTR ? 0 : errno};
    if (written == 0) return (NativeFill){0, EIO};
    return (NativeFill){(uintptr_t)written, 0};
#endif
}
