#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { void *handle; int32_t code; } NativeStreamOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } NativeStreamIo;
typedef struct { int32_t code; } NativeStreamClose;
typedef struct { FILE *handle; bool writing; } StreamFile;
typedef struct { NativeStreamIo io; NativeStreamClose close; } StreamOp;
typedef struct { FILE *handle; int32_t code; } NativeOpen;

extern NativeOpen zstd_file_open(uint8_t *, uintptr_t, int32_t);

NativeStreamOpen zstd_stream_file_open(uint8_t *path, uintptr_t length, int32_t mode) {
    if (mode < 0 || mode > 2) return (NativeStreamOpen){NULL, EINVAL};
    NativeOpen opened = zstd_file_open(path, length, mode);
    if (opened.code) return (NativeStreamOpen){NULL, opened.code};
    StreamFile *file = malloc(sizeof(*file));
    if (!file) { fclose(opened.handle); return (NativeStreamOpen){NULL, ENOMEM}; }
    *file = (StreamFile){opened.handle, mode != 0};
    return (NativeStreamOpen){file, 0};
}

void *zstd_stream_file_read_start(StreamFile *file, uint8_t *target, uintptr_t capacity) {
    if (!file || file->writing) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    errno = 0;
    size_t count = fread(target, 1, capacity, file->handle);
    op->io = (NativeStreamIo){count, ferror(file->handle) ? (errno ? errno : EIO) : 0,
                              feof(file->handle) ? 1 : 0};
    return op;
}

void *zstd_stream_file_write_start(StreamFile *file, const uint8_t *source, uintptr_t length) {
    if (!file || !file->writing) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    errno = 0;
    size_t count = fwrite(source, 1, length, file->handle);
    op->io = (NativeStreamIo){count, count < length ? (errno ? errno : EIO) : 0, 0};
    return op;
}

bool zstd_stream_file_ready(StreamOp *op) { return op != NULL; }

NativeStreamIo zstd_stream_file_release(StreamOp *op) {
    if (!op) abort();
    NativeStreamIo result = op->io;
    free(op);
    return result;
}

void *zstd_stream_file_close_start(StreamFile *file) {
    if (!file) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    errno = 0;
    op->close.code = fclose(file->handle) == 0 ? 0 : (errno ? errno : EIO);
    free(file);
    return op;
}

NativeStreamClose zstd_stream_file_close_release(StreamOp *op) {
    if (!op) abort();
    NativeStreamClose result = op->close;
    free(op);
    return result;
}
