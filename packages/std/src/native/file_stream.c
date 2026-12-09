#include "file_native.h"
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>

typedef struct { void *handle; int32_t code; } NativeStreamOpen;
typedef struct { int32_t code; } NativeStreamClose;
typedef struct { FileHandle handle; int32_t mode; } StreamFile;
typedef struct { NativeIo io; NativeStreamClose close; } StreamOp;

NativeStreamOpen zstd_stream_file_open(uint8_t *path, uintptr_t length, int32_t mode) {
    if (mode < ZSTD_FILE_READ || mode > ZSTD_FILE_APPEND) return (NativeStreamOpen){NULL, EINVAL};
    NativeOpen opened = zstd_file_open(path, length, mode);
    if (opened.code) return (NativeStreamOpen){NULL, opened.code};
    StreamFile *file = malloc(sizeof(*file));
    if (!file) { zstd_file_close(opened.handle); return (NativeStreamOpen){NULL, ENOMEM}; }
    *file = (StreamFile){opened.handle, mode};
    return (NativeStreamOpen){file, 0};
}

void *zstd_stream_file_read_start(StreamFile *file, uint8_t *target, uintptr_t capacity) {
    if (!file || file->mode != ZSTD_FILE_READ) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    op->io = zstd_file_read(file->handle, target, 0, capacity);
    return op;
}

void *zstd_stream_file_write_start(StreamFile *file, const uint8_t *source, uintptr_t length) {
    if (!file || file->mode == ZSTD_FILE_READ) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    op->io = zstd_file_write(file->handle, source, length, file->mode == ZSTD_FILE_APPEND);
    return op;
}

bool zstd_stream_file_ready(StreamOp *op) { return op != NULL; }

NativeIo zstd_stream_file_release(StreamOp *op) {
    if (!op) abort();
    NativeIo result = op->io;
    free(op);
    return result;
}

void *zstd_stream_file_close_start(StreamFile *file) {
    if (!file) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    op->close.code = zstd_file_close(file->handle);
    free(file);
    return op;
}

NativeStreamClose zstd_stream_file_close_release(StreamOp *op) {
    if (!op) abort();
    NativeStreamClose result = op->close;
    free(op);
    return result;
}
