#define filesystem_stream_u8_read mock_stream_read
#define filesystem_stream_u8_cancel_read mock_cancel_read
#define wasip3_waitable_join mock_waitable_join
#include "../../packages/std/src/native/wasi/file_stream.c"

#include <assert.h>

static void (*completion)(void *, uint32_t);
static void (*cancellation)(void *);
static void *context;
static uint32_t cancel_status;
static int detached;
static int rejoined;
static int unregistered;

wasip3_waitable_status_t mock_stream_read(filesystem_stream_u8_t reader,
                                          uint8_t *buffer, size_t capacity) {
    assert(reader == 7 && buffer && capacity == 8);
    return WASIP3_WAITABLE_STATUS_BLOCKED;
}

wasip3_waitable_status_t mock_cancel_read(filesystem_stream_u8_t reader) {
    assert(reader == 7);
    return cancel_status;
}

void mock_waitable_join(uint32_t handle, wasip3_waitable_set_t set) {
    assert(handle == 7 && set == 0);
}

bool zeo_wit_register_waitable(uint32_t handle, uint32_t event,
                               void (*done)(void *, uint32_t),
                               void (*cancelled)(void *), void *raw) {
    assert(handle == 7 && event == WASIP3_EVENT_STREAM_READ);
    completion = done;
    cancellation = cancelled;
    context = raw;
    return true;
}

void zeo_wit_unregister_waitable(uint32_t handle) {
    assert(handle == 7);
    ++unregistered;
}

void zeo_wit_detach_waitable(uint32_t handle) {
    assert(handle == 7);
    ++detached;
}

void zeo_wit_rejoin_waitable(uint32_t handle) {
    assert(handle == 7);
    ++rejoined;
}

int main(void) {
    StreamFile file = {.reader = 7};
    uint8_t buffer[8] = {0};
    StreamOp *pending = zstd_stream_file_read_start(&file, buffer, sizeof(buffer));
    assert(!zstd_stream_file_ready(pending));
    cancel_status = WASIP3_WAITABLE_STATUS_BLOCKED;
    cancellation(context);
    assert(!zstd_stream_file_ready(pending) && detached == 1 && rejoined == 1);
    completion(context, WASIP3_WAITABLE_CANCELLED);
    assert(zstd_stream_file_ready(pending));
    NativeStreamIo outcome = zstd_stream_file_release(pending);
    assert(outcome.code == ZSTD_STREAM_CANCELLED && outcome.count == 0);
    assert(unregistered == 1 && buffer[0] == 0);

    pending = zstd_stream_file_read_start(&file, buffer, sizeof(buffer));
    cancel_status = WASIP3_WAITABLE_CANCELLED;
    cancellation(context);
    assert(zstd_stream_file_ready(pending));
    outcome = zstd_stream_file_release(pending);
    assert(outcome.code == ZSTD_STREAM_CANCELLED && outcome.count == 0);
    assert(detached == 2 && rejoined == 1 && unregistered == 2);
    return 0;
}
