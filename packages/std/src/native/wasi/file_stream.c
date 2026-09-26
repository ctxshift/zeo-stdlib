#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wasi/__generated_wasip3.h>

extern bool zeo_wit_register_waitable(uint32_t, uint32_t, void (*)(void *, uint32_t), void (*)(void *), void *) __attribute__((weak));
extern void zeo_wit_unregister_waitable(uint32_t) __attribute__((weak));
extern void zeo_wit_detach_waitable(uint32_t) __attribute__((weak));
extern void zeo_wit_rejoin_waitable(uint32_t) __attribute__((weak));

typedef struct { void *handle; int32_t code; } NativeStreamOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } NativeStreamIo;
typedef struct { int32_t code; } NativeStreamClose;
enum { ZSTD_STREAM_CANCELLED = -1 };

typedef struct {
    filesystem_own_descriptor_t descriptor;
    filesystem_stream_u8_t reader;
    filesystem_stream_u8_writer_t writer;
    filesystem_future_result_void_error_code_t terminal;
    bool writing;
    bool stream_closed;
} StreamFile;

typedef struct {
    StreamFile *file;
    uint32_t handle;
    uint32_t code;
    uintptr_t capacity;
    filesystem_result_void_error_code_t result;
    bool ready;
    bool registered;
    bool closing;
    bool writing;
} StreamOp;

static void complete(void *raw, uint32_t code) {
    StreamOp *op = raw;
    op->code = code;
    op->ready = true;
}

static void cancel(void *raw) {
    StreamOp *op = raw;
    zeo_wit_detach_waitable(op->handle);
    uint32_t code = op->closing
        ? filesystem_future_result_void_error_code_cancel_read(op->handle)
        : op->writing ? filesystem_stream_u8_cancel_write(op->handle)
                      : filesystem_stream_u8_cancel_read(op->handle);
    if (code == WASIP3_WAITABLE_STATUS_BLOCKED) {
        zeo_wit_rejoin_waitable(op->handle);
        return;
    }
    complete(op, code);
    zeo_wit_unregister_waitable(op->handle);
    op->registered = false;
}

static void wait_or_register(StreamOp *op, uint32_t event) {
    if (op->code != WASIP3_WAITABLE_STATUS_BLOCKED) {
        op->ready = true;
        return;
    }
    if (zeo_wit_register_waitable && zeo_wit_register_waitable(
            op->handle, event, complete, cancel, op)) {
        op->registered = true;
        return;
    }
    wasip3_waitable_set_t set = wasip3_waitable_set_new();
    wasip3_waitable_join(op->handle, set);
    wasip3_event_t result = {0};
    wasip3_waitable_set_wait(set, &result);
    wasip3_waitable_join(op->handle, 0);
    wasip3_waitable_set_drop(set);
    if (result.event != event || result.waitable != op->handle) abort();
    complete(op, result.code);
}

static void release_wait(StreamOp *op) {
    if (op->registered) {
        wasip3_waitable_join(op->handle, 0);
        zeo_wit_unregister_waitable(op->handle);
    }
}

static bool path_under(const uint8_t *path, size_t length,
                       wasip3_string_t prefix, size_t *relative) {
    if (!prefix.len || prefix.len > length || memcmp(path, prefix.ptr, prefix.len))
        return false;
    if (prefix.len == 1 && prefix.ptr[0] == '/') {
        *relative = 1;
        return length > 1;
    }
    if (length <= prefix.len || path[prefix.len] != '/') return false;
    *relative = prefix.len + 1;
    return *relative < length;
}

NativeStreamOpen zstd_stream_file_open(const uint8_t *path, uintptr_t length, int32_t mode) {
    if (!path || !length || length >= 4096 || memchr(path, 0, length) || mode < 0 || mode > 2)
        return (NativeStreamOpen){NULL, EINVAL};
    filesystem_preopens_list_tuple2_own_descriptor_string_t roots = {0};
    filesystem_preopens_get_directories(&roots);
    size_t best = SIZE_MAX;
    size_t relative = 0;
    for (size_t i = 0; i < roots.len; ++i) {
        size_t candidate = 0;
        if (path_under(path, length, roots.ptr[i].f1, &candidate) &&
            (best == SIZE_MAX || candidate > relative)) {
            best = i;
            relative = candidate;
        }
    }
    filesystem_own_descriptor_t descriptor = {0};
    filesystem_error_code_t error = {0};
    bool opened = false;
    if (best != SIZE_MAX) {
        filesystem_open_flags_t open_flags = 0;
        filesystem_descriptor_flags_t flags = 0;
        if (mode == 0 || mode == 3) flags |= FILESYSTEM_DESCRIPTOR_FLAGS_READ;
        if (mode != 0) flags |= FILESYSTEM_DESCRIPTOR_FLAGS_WRITE;
        if (mode == 1) open_flags = FILESYSTEM_OPEN_FLAGS_CREATE | FILESYSTEM_OPEN_FLAGS_TRUNCATE;
        if (mode == 2) open_flags = FILESYSTEM_OPEN_FLAGS_CREATE;
        wasip3_string_t tail = {(uint8_t *)path + relative, length - relative};
        opened = filesystem_method_descriptor_open_at(
            filesystem_borrow_descriptor(roots.ptr[best].f0), 0, &tail,
            open_flags, flags, &descriptor, &error);
    }
    for (size_t i = 0; i < roots.len; ++i) {
        filesystem_descriptor_drop_own(roots.ptr[i].f0);
        wasip3_string_free(&roots.ptr[i].f1);
    }
    free(roots.ptr);
    if (!opened) {
        int32_t code = best == SIZE_MAX ? EACCES : (int32_t)error.tag + 1;
        if (best != SIZE_MAX) filesystem_error_code_free(&error);
        return (NativeStreamOpen){NULL, code};
    }
    StreamFile *file = calloc(1, sizeof(*file));
    if (!file) {
        filesystem_descriptor_drop_own(descriptor);
        return (NativeStreamOpen){NULL, ENOMEM};
    }
    file->descriptor = descriptor;
    file->writing = mode != 0;
    if (file->writing) {
        filesystem_stream_u8_t reader = filesystem_stream_u8_new(&file->writer);
        file->terminal = mode == 2
            ? filesystem_method_descriptor_append_via_stream(filesystem_borrow_descriptor(descriptor), reader)
            : filesystem_method_descriptor_write_via_stream(filesystem_borrow_descriptor(descriptor), reader, 0);
    } else {
        filesystem_tuple2_stream_u8_future_result_void_error_code_t pair = {0};
        filesystem_method_descriptor_read_via_stream(filesystem_borrow_descriptor(descriptor), 0, &pair);
        file->reader = pair.f0;
        file->terminal = pair.f1;
    }
    return (NativeStreamOpen){file, 0};
}

void *zstd_stream_file_read_start(StreamFile *file, uint8_t *target, uintptr_t capacity) {
    if (!file || file->writing || (!target && capacity)) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    op->file = file;
    op->handle = file->reader;
    op->capacity = capacity;
    if (file->stream_closed) {
        op->code = WASIP3_WAITABLE_DROPPED;
        op->ready = true;
        return op;
    }
    op->code = filesystem_stream_u8_read(file->reader, target, capacity);
    wait_or_register(op, WASIP3_EVENT_STREAM_READ);
    return op;
}

void *zstd_stream_file_write_start(StreamFile *file, const uint8_t *source, uintptr_t length) {
    if (!file || !file->writing || file->stream_closed || (!source && length)) abort();
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    op->file = file;
    op->writing = true;
    op->handle = file->writer;
    op->capacity = length;
    op->code = filesystem_stream_u8_write(file->writer, source, length);
    wait_or_register(op, WASIP3_EVENT_STREAM_WRITE);
    return op;
}

bool zstd_stream_file_ready(StreamOp *op) { return op->ready; }

NativeStreamIo zstd_stream_file_release(StreamOp *op) {
    if (!op || !op->ready) abort();
    release_wait(op);
    uint32_t state = WASIP3_WAITABLE_STATE(op->code);
    uintptr_t count = WASIP3_WAITABLE_COUNT(op->code);
    if (count > op->capacity) abort();
    NativeStreamIo result = {count, 0, state == WASIP3_WAITABLE_DROPPED};
    if (state == WASIP3_WAITABLE_CANCELLED) result.code = ZSTD_STREAM_CANCELLED;
    else if (state == WASIP3_WAITABLE_DROPPED && op->writing) result.code = EPIPE;
    else if (state != WASIP3_WAITABLE_COMPLETED && state != WASIP3_WAITABLE_DROPPED)
        result.code = EIO;
    if (result.eof) op->file->stream_closed = true;
    free(op);
    return result;
}

void *zstd_stream_file_close_start(StreamFile *file) {
    if (!file) abort();
    if (file->writing) filesystem_stream_u8_drop_writable(file->writer);
    else filesystem_stream_u8_drop_readable(file->reader);
    StreamOp *op = calloc(1, sizeof(*op));
    if (!op) abort();
    op->file = file;
    op->closing = true;
    op->handle = file->terminal;
    op->code = filesystem_future_result_void_error_code_read(file->terminal, &op->result);
    wait_or_register(op, WASIP3_EVENT_FUTURE_READ);
    return op;
}

NativeStreamClose zstd_stream_file_close_release(StreamOp *op) {
    if (!op || !op->ready || !op->closing) abort();
    release_wait(op);
    uint32_t state = WASIP3_WAITABLE_STATE(op->code);
    int32_t code = 0;
    if (state == WASIP3_WAITABLE_COMPLETED)
        code = op->result.is_err ? (int32_t)op->result.val.err.tag + 1 : 0;
    else code = state == WASIP3_WAITABLE_CANCELLED ? ZSTD_STREAM_CANCELLED : EIO;
    if (state == WASIP3_WAITABLE_COMPLETED)
        filesystem_result_void_error_code_free(&op->result);
    filesystem_future_result_void_error_code_drop_readable(op->file->terminal);
    filesystem_descriptor_drop_own(op->file->descriptor);
    free(op->file);
    free(op);
    return (NativeStreamClose){code};
}
