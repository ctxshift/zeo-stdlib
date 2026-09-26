#include "socket_address.h"
#include <errno.h>
#include <stdlib.h>

typedef struct { void *handle; int32_t code; uint16_t port; } ZOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } ZIo;
enum { Z_PENDING = 1, Z_INVALID = -10001, Z_CANCELLED = -10000 };

extern void *zstd_wasi_waitable_register(void *, uint32_t, uint32_t,
    void (*)(void *, uint32_t), void (*)(void *), void *);
extern void zstd_wasi_waitable_unregister(void *);
extern void zstd_wasi_waitable_detach(void *);
extern void zstd_wasi_waitable_rejoin(void *);

typedef struct {
    void *loop;
    sockets_own_tcp_socket_t socket;
    sockets_stream_own_tcp_socket_t accepts;
    sockets_stream_u8_t reader;
    sockets_stream_u8_writer_t writer;
    sockets_future_result_void_error_code_t read_end;
    sockets_future_result_void_error_code_t write_end;
    sockets_result_void_error_code_t connect_result;
    sockets_method_tcp_socket_connect_args_t connect_args;
    sockets_own_tcp_socket_t accepted_socket;
    wasip3_subtask_t connect_task;
    void *accept_wait;
    void *connect_wait;
    void *read_wait;
    void *write_wait;
    uint32_t accept_status;
    uint32_t read_status;
    uint32_t write_status;
    size_t read_capacity;
    size_t write_capacity;
    bool listener;
    bool connected;
    bool connect_pending;
    bool accept_pending;
    bool read_pending;
    bool write_pending;
    bool reading;
    bool writing;
} ZTcp;

int32_t zstd_tcp_connect_cancel(ZTcp *socket);
int32_t zstd_tcp_read_cancel(ZTcp *socket);
int32_t zstd_tcp_write_cancel(ZTcp *socket);

static sockets_borrow_tcp_socket_t borrow(ZTcp *socket) {
    return sockets_borrow_tcp_socket(socket->socket);
}

static void accepted(void *context, uint32_t code) {
    ZTcp *socket = context;
    socket->accept_status = code;
    socket->accept_pending = false;
}
static void connected(void *context, uint32_t code) {
    ZTcp *socket = context;
    socket->connect_pending = false;
    socket->connected = code == WASIP3_SUBTASK_RETURNED && !socket->connect_result.is_err;
}
static void read_done(void *context, uint32_t code) {
    ZTcp *socket = context;
    socket->read_status = code;
    socket->read_pending = false;
}
static void write_done(void *context, uint32_t code) {
    ZTcp *socket = context;
    socket->write_status = code;
    socket->write_pending = false;
}
static void cancel_connect(void *context) {
    ZTcp *socket = context;
    if (socket->connect_pending) (void)zstd_tcp_connect_cancel(socket);
}
static void cancel_read(void *context) {
    ZTcp *socket = context;
    if (socket->read_pending) (void)zstd_tcp_read_cancel(socket);
}
static void cancel_write(void *context) {
    ZTcp *socket = context;
    if (socket->write_pending) (void)zstd_tcp_write_cancel(socket);
}

static ZOpen create(void *loop, sockets_ip_socket_address_t *address) {
    sockets_error_code_t error = {0};
    sockets_own_tcp_socket_t handle = {0};
    sockets_ip_address_family_t family = address->tag == SOCKETS_IP_SOCKET_ADDRESS_IPV4
        ? SOCKETS_IP_ADDRESS_FAMILY_IPV4 : SOCKETS_IP_ADDRESS_FAMILY_IPV6;
    if (!sockets_static_tcp_socket_create(family, &handle, &error))
        return (ZOpen){NULL, zstd_socket_error(&error), 0};
    ZTcp *socket = calloc(1, sizeof(*socket));
    if (!socket) {
        sockets_tcp_socket_drop_own(handle);
        return (ZOpen){NULL, ENOMEM, 0};
    }
    socket->loop = loop;
    socket->socket = handle;
    return (ZOpen){socket, 0, 0};
}

ZOpen zstd_tcp_listen(void *loop, const uint8_t *host, uintptr_t length,
                      uint16_t port, int32_t backlog) {
    sockets_ip_socket_address_t address = {0};
    if (backlog <= 0 || !zstd_socket_address(host, length, port, &address))
        return (ZOpen){NULL, Z_INVALID, 0};
    ZOpen opened = create(loop, &address);
    if (opened.code) return opened;
    ZTcp *socket = opened.handle;
    sockets_error_code_t error = {0};
    int32_t code = 0;
    if (!sockets_method_tcp_socket_bind(borrow(socket), &address, &error))
        code = zstd_socket_error(&error);
    else if (!sockets_method_tcp_socket_set_listen_backlog_size(borrow(socket), (uint64_t)backlog, &error))
        code = zstd_socket_error(&error);
    else if (!sockets_method_tcp_socket_listen(borrow(socket), &socket->accepts, &error))
        code = zstd_socket_error(&error);
    if (code) {
        sockets_tcp_socket_drop_own(socket->socket);
        free(socket);
        return (ZOpen){NULL, code, 0};
    }
    socket->listener = true;
    if (!sockets_method_tcp_socket_get_local_address(borrow(socket), &address, &error))
        code = zstd_socket_error(&error);
    if (code) {
        sockets_stream_own_tcp_socket_drop_readable(socket->accepts);
        sockets_tcp_socket_drop_own(socket->socket);
        free(socket);
        return (ZOpen){NULL, code, 0};
    }
    opened.port = address.tag == SOCKETS_IP_SOCKET_ADDRESS_IPV4
        ? address.val.ipv4.port : address.val.ipv6.port;
    return opened;
}

ZOpen zstd_tcp_accept(ZTcp *listener) {
    if (!listener || !listener->listener) return (ZOpen){NULL, Z_INVALID, 0};
    if (listener->accept_pending) return (ZOpen){NULL, Z_PENDING, 0};
    uint32_t status;
    if (listener->accept_wait) {
        zstd_wasi_waitable_unregister(listener->accept_wait);
        listener->accept_wait = NULL;
        status = listener->accept_status;
    } else status = sockets_stream_own_tcp_socket_read(listener->accepts, &listener->accepted_socket, 1);
    if (status == WASIP3_WAITABLE_STATUS_BLOCKED) {
        listener->accept_pending = true;
        listener->accept_wait = zstd_wasi_waitable_register(listener->loop, listener->accepts,
            WASIP3_EVENT_STREAM_READ, accepted, NULL, listener);
        if (!listener->accept_wait) abort();
        return (ZOpen){NULL, Z_PENDING, 0};
    }
    if (WASIP3_WAITABLE_STATE(status) != WASIP3_WAITABLE_COMPLETED || !WASIP3_WAITABLE_COUNT(status))
        return (ZOpen){NULL, EIO, 0};
    ZTcp *socket = calloc(1, sizeof(*socket));
    if (!socket) { sockets_tcp_socket_drop_own(listener->accepted_socket); return (ZOpen){NULL, ENOMEM, 0}; }
    socket->loop = listener->loop;
    socket->socket = listener->accepted_socket;
    socket->connected = true;
    return (ZOpen){socket, 0, 0};
}

ZOpen zstd_tcp_connect(void *loop, const uint8_t *host, uintptr_t length, uint16_t port) {
    sockets_ip_socket_address_t address = {0};
    if (!port || !zstd_socket_address(host, length, port, &address))
        return (ZOpen){NULL, Z_INVALID, 0};
    ZOpen opened = create(loop, &address);
    if (opened.code) return opened;
    ZTcp *socket = opened.handle;
    socket->connect_args = (sockets_method_tcp_socket_connect_args_t){borrow(socket), address};
    uint32_t status = sockets_method_tcp_socket_connect(&socket->connect_args, &socket->connect_result);
    switch (WASIP3_SUBTASK_STATE(status)) {
        case WASIP3_SUBTASK_RETURNED:
            socket->connected = !socket->connect_result.is_err;
            break;
        case WASIP3_SUBTASK_STARTED:
            socket->connect_pending = true;
            socket->connect_task = WASIP3_SUBTASK_HANDLE(status);
            socket->connect_wait = zstd_wasi_waitable_register(loop, socket->connect_task,
                WASIP3_EVENT_SUBTASK, connected, cancel_connect, socket);
            if (!socket->connect_wait) abort();
            break;
        default:
            sockets_tcp_socket_drop_own(socket->socket);
            free(socket);
            return (ZOpen){NULL, EIO, 0};
    }
    return opened;
}

int32_t zstd_tcp_connect_status(ZTcp *socket) {
    if (socket->connect_pending) return Z_PENDING;
    if (socket->connect_wait) {
        zstd_wasi_waitable_unregister(socket->connect_wait);
        socket->connect_wait = NULL;
    }
    if (socket->connected) return 0;
    return socket->connect_result.is_err ? zstd_socket_error(&socket->connect_result.val.err) : Z_CANCELLED;
}

int32_t zstd_tcp_connect_cancel(ZTcp *socket) {
    if (!socket->connect_pending) return 0;
    zstd_wasi_waitable_detach(socket->connect_wait);
    uint32_t status = wasip3_subtask_cancel(socket->connect_task);
    if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_STARTED_CANCELLED) {
        zstd_wasi_waitable_rejoin(socket->connect_wait);
        return 0;
    }
    if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_RETURNED_CANCELLED ||
        WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_RETURNED) {
        socket->connect_pending = false;
        return 0;
    }
    return EIO;
}

static void ensure_reader(ZTcp *socket) {
    if (socket->reading) return;
    sockets_tuple2_stream_u8_future_result_void_error_code_t pair = {0};
    sockets_method_tcp_socket_receive(borrow(socket), &pair);
    socket->reader = pair.f0;
    socket->read_end = pair.f1;
    socket->reading = true;
}
static void ensure_writer(ZTcp *socket) {
    if (socket->writing) return;
    sockets_stream_u8_t stream = sockets_stream_u8_new(&socket->writer);
    socket->write_end = sockets_method_tcp_socket_send(borrow(socket), stream);
    socket->writing = true;
}

int32_t zstd_tcp_read_begin(ZTcp *socket, uint8_t *target, uintptr_t length) {
    if (!socket || !socket->connected || socket->listener || !target || !length || socket->read_pending)
        return Z_INVALID;
    ensure_reader(socket);
    if (socket->read_wait) { zstd_wasi_waitable_unregister(socket->read_wait); socket->read_wait = NULL; }
    socket->read_capacity = length;
    socket->read_status = sockets_stream_u8_read(socket->reader, target, length);
    if (socket->read_status == WASIP3_WAITABLE_STATUS_BLOCKED) {
        socket->read_pending = true;
        socket->read_wait = zstd_wasi_waitable_register(socket->loop, socket->reader,
            WASIP3_EVENT_STREAM_READ, read_done, cancel_read, socket);
        if (!socket->read_wait) abort();
    }
    return 0;
}
ZIo zstd_tcp_read_status(ZTcp *socket) {
    if (socket->read_pending) return (ZIo){0, Z_PENDING, 0};
    uint32_t state = WASIP3_WAITABLE_STATE(socket->read_status);
    size_t count = WASIP3_WAITABLE_COUNT(socket->read_status);
    if (count > socket->read_capacity) abort();
    return (ZIo){count, state == WASIP3_WAITABLE_COMPLETED ? 0 :
        state == WASIP3_WAITABLE_CANCELLED ? Z_CANCELLED : EIO,
        state == WASIP3_WAITABLE_DROPPED};
}
int32_t zstd_tcp_read_cancel(ZTcp *socket) {
    if (!socket->read_pending) return 0;
    zstd_wasi_waitable_detach(socket->read_wait);
    uint32_t status = sockets_stream_u8_cancel_read(socket->reader);
    if (status == WASIP3_WAITABLE_STATUS_BLOCKED) {
        zstd_wasi_waitable_rejoin(socket->read_wait);
        return EBUSY;
    }
    else read_done(socket, status);
    return 0;
}

int32_t zstd_tcp_write_begin(ZTcp *socket, const uint8_t *source, uintptr_t length) {
    if (!socket || !socket->connected || socket->listener || !source || !length || socket->write_pending)
        return Z_INVALID;
    ensure_writer(socket);
    if (socket->write_wait) { zstd_wasi_waitable_unregister(socket->write_wait); socket->write_wait = NULL; }
    socket->write_capacity = length;
    socket->write_status = sockets_stream_u8_write(socket->writer, source, length);
    if (socket->write_status == WASIP3_WAITABLE_STATUS_BLOCKED) {
        socket->write_pending = true;
        socket->write_wait = zstd_wasi_waitable_register(socket->loop, socket->writer,
            WASIP3_EVENT_STREAM_WRITE, write_done, cancel_write, socket);
        if (!socket->write_wait) abort();
    }
    return 0;
}
ZIo zstd_tcp_write_status(ZTcp *socket) {
    if (socket->write_pending) return (ZIo){0, Z_PENDING, 0};
    uint32_t state = WASIP3_WAITABLE_STATE(socket->write_status);
    size_t count = WASIP3_WAITABLE_COUNT(socket->write_status);
    if (count > socket->write_capacity) abort();
    return (ZIo){count, state == WASIP3_WAITABLE_COMPLETED ? 0 :
        state == WASIP3_WAITABLE_CANCELLED ? Z_CANCELLED : EPIPE, 0};
}
int32_t zstd_tcp_write_cancel(ZTcp *socket) {
    if (!socket->write_pending) return 0;
    zstd_wasi_waitable_detach(socket->write_wait);
    uint32_t status = sockets_stream_u8_cancel_write(socket->writer);
    if (status == WASIP3_WAITABLE_STATUS_BLOCKED) zstd_wasi_waitable_rejoin(socket->write_wait);
    else write_done(socket, status);
    return 0;
}

static int32_t finish_future(sockets_future_result_void_error_code_t future, bool cancel_pending) {
    sockets_result_void_error_code_t result = {0};
    uint32_t status = sockets_future_result_void_error_code_read(future, &result);
    if (status == WASIP3_WAITABLE_STATUS_BLOCKED && cancel_pending)
        status = sockets_future_result_void_error_code_cancel_read(future);
    if (status == WASIP3_WAITABLE_STATUS_BLOCKED) {
        wasip3_waitable_set_t set = wasip3_waitable_set_new();
        wasip3_waitable_join(future, set);
        wasip3_event_t event = {0};
        wasip3_waitable_set_wait(set, &event);
        wasip3_waitable_join(future, 0);
        wasip3_waitable_set_drop(set);
        if (event.event != WASIP3_EVENT_FUTURE_READ || event.waitable != future) abort();
        status = event.code;
    }
    int32_t code = 0;
    if (WASIP3_WAITABLE_STATE(status) == WASIP3_WAITABLE_COMPLETED) {
        if (result.is_err) code = zstd_socket_error(&result.val.err);
    } else if (WASIP3_WAITABLE_STATE(status) != WASIP3_WAITABLE_CANCELLED) code = EIO;
    sockets_future_result_void_error_code_drop_readable(future);
    return code;
}

int32_t zstd_tcp_close(ZTcp *socket) {
    if (!socket) return EINVAL;
    if (socket->connect_pending || socket->read_pending || socket->write_pending) return EBUSY;
    if (socket->accept_wait && socket->accept_pending) {
        zstd_wasi_waitable_detach(socket->accept_wait);
        uint32_t status = sockets_stream_own_tcp_socket_cancel_read(socket->accepts);
        if (status == WASIP3_WAITABLE_STATUS_BLOCKED) {
            wasip3_waitable_set_t set = wasip3_waitable_set_new();
            wasip3_waitable_join(socket->accepts, set);
            wasip3_event_t event = {0};
            wasip3_waitable_set_wait(set, &event);
            wasip3_waitable_join(socket->accepts, 0);
            wasip3_waitable_set_drop(set);
            if (event.event != WASIP3_EVENT_STREAM_READ || event.waitable != socket->accepts) abort();
            status = event.code;
        }
        socket->accept_status = status;
    }
    if (socket->accept_wait && WASIP3_WAITABLE_STATE(socket->accept_status) == WASIP3_WAITABLE_COMPLETED
        && WASIP3_WAITABLE_COUNT(socket->accept_status))
        sockets_tcp_socket_drop_own(socket->accepted_socket);
    zstd_wasi_waitable_unregister(socket->accept_wait);
    zstd_wasi_waitable_unregister(socket->connect_wait);
    zstd_wasi_waitable_unregister(socket->read_wait);
    zstd_wasi_waitable_unregister(socket->write_wait);
    if (socket->listener) sockets_stream_own_tcp_socket_drop_readable(socket->accepts);
    if (socket->reading) sockets_stream_u8_drop_readable(socket->reader);
    if (socket->writing) sockets_stream_u8_drop_writable(socket->writer);
    int32_t code = socket->writing ? finish_future(socket->write_end, false) : 0;
    if (socket->reading) {
        int32_t read_code = finish_future(socket->read_end, true);
        if (!code) code = read_code;
    }
    if (socket->connect_task) wasip3_subtask_drop(socket->connect_task);
    sockets_tcp_socket_drop_own(socket->socket);
    free(socket);
    return code;
}
