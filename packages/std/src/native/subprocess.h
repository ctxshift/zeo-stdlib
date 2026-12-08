#ifndef ZSTD_SUBPROCESS_H
#define ZSTD_SUBPROCESS_H

#include <stdint.h>

enum { ZSTD_SUBPROCESS_UNSUPPORTED = 1 };

typedef struct { void *handle; int32_t code; } ProcessOwner;
typedef struct { int64_t exit_code; int32_t signal; int32_t done; int32_t code; } ProcessStatus;
typedef struct { uintptr_t count; int32_t code; } ProcessTransfer;

#endif
