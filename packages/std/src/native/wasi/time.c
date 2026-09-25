#include <stdint.h>
#include <wasi/__generated_wasip3.h>

typedef struct { int64_t seconds; int32_t nanoseconds; int32_t code; } UtcNow;

uint64_t zstd_time_monotonic_ns(void) {
    return monotonic_clock_now();
}

UtcNow zstd_time_utc_now(void) {
    system_clock_instant_t time;
    system_clock_now(&time);
    return (UtcNow){time.seconds, (int32_t)time.nanoseconds, 0};
}
