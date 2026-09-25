#include <errno.h>
#include <stdint.h>
#include <sys/random.h>

enum { ENTROPY_CHUNK_LIMIT = 256 };

int32_t zstd_random_fill(uint8_t *target, uintptr_t length) {
    if (!target && length != 0) return EINVAL;
    while (length != 0) {
        size_t count = length > ENTROPY_CHUNK_LIMIT ? ENTROPY_CHUNK_LIMIT : (size_t)length;
        if (getentropy(target, count) != 0) return errno != 0 ? errno : EIO;
        target += count;
        length -= count;
    }
    return 0;
}
