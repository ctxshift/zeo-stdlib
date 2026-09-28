#include <errno.h>
#include <stdint.h>
#include <sys/random.h>

enum { ENTROPY_CHUNK_LIMIT = 256 };

typedef struct { uintptr_t count; int32_t code; } NativeFill;

NativeFill zstd_random_fill_once(uint8_t *target, uintptr_t length) {
    if (!target && length != 0) return (NativeFill){0, EINVAL};
    size_t count = length > ENTROPY_CHUNK_LIMIT ? ENTROPY_CHUNK_LIMIT : (size_t)length;
    if (getentropy(target, count) != 0)
        return (NativeFill){0, errno != 0 ? errno : EIO};
    return (NativeFill){(uintptr_t)count, 0};
}
