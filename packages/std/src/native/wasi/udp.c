#include "socket_address.h"
#include <errno.h>
#include <stdlib.h>

typedef struct { void *handle; int32_t code; uint16_t port; } ZOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } ZIo;
typedef struct { uintptr_t count; uintptr_t sender_length; int32_t code;
                 uint16_t sender_port; int32_t truncated; } ZReceive;
enum { Z_PENDING = 1, Z_INVALID = -10001, Z_CANCELLED = -10000 };

extern void *zstd_wasi_waitable_register(void *, uint32_t, uint32_t,
    void (*)(void *, uint32_t), void (*)(void *), void *);
extern void zstd_wasi_waitable_unregister(void *);
extern void zstd_wasi_waitable_detach(void *);
extern void zstd_wasi_waitable_rejoin(void *);

typedef struct {
    void *loop;
    sockets_own_udp_socket_t socket;
    sockets_method_udp_socket_send_args_t send_args;
    sockets_result_void_error_code_t send_result;
    sockets_result_tuple2_list_u8_ip_socket_address_error_code_t receive_result;
    wasip3_subtask_t send_task;
    wasip3_subtask_t receive_task;
    void *send_wait;
    void *receive_wait;
    uint8_t *target;
    size_t capacity;
    size_t sent;
    uint32_t send_event;
    uint32_t receive_event;
    int32_t send_code;
    int32_t receive_code;
    bool send_pending;
    bool receive_pending;
    bool send_checked;
    bool receive_checked;
} ZUdp;

int32_t zstd_udp_send_cancel(ZUdp *socket);
int32_t zstd_udp_receive_cancel(ZUdp *socket);

static sockets_borrow_udp_socket_t borrow(ZUdp *socket) {
    return sockets_borrow_udp_socket(socket->socket);
}
static void sent(void *context, uint32_t code) {
    ZUdp *socket = context;
    socket->send_event = code;
    socket->send_pending = false;
}
static void received(void *context, uint32_t code) {
    ZUdp *socket = context;
    socket->receive_event = code;
    socket->receive_pending = false;
}
static void cancel_send(void *context) { (void)zstd_udp_send_cancel(context); }
static void cancel_receive(void *context) { (void)zstd_udp_receive_cancel(context); }

ZOpen zstd_udp_bind(void *loop, const uint8_t *host, uintptr_t length, uint16_t port) {
    sockets_ip_socket_address_t address = {0};
    if (!zstd_socket_address(host, length, port, &address)) return (ZOpen){NULL, Z_INVALID, 0};
    sockets_ip_address_family_t family = address.tag == SOCKETS_IP_SOCKET_ADDRESS_IPV4
        ? SOCKETS_IP_ADDRESS_FAMILY_IPV4 : SOCKETS_IP_ADDRESS_FAMILY_IPV6;
    sockets_own_udp_socket_t handle = {0};
    sockets_error_code_t error = {0};
    if (!sockets_static_udp_socket_create(family, &handle, &error))
        return (ZOpen){NULL, zstd_socket_error(&error), 0};
    if (!sockets_method_udp_socket_bind(sockets_borrow_udp_socket(handle), &address, &error)) {
        int32_t code = zstd_socket_error(&error);
        sockets_udp_socket_drop_own(handle);
        return (ZOpen){NULL, code, 0};
    }
    ZUdp *socket = calloc(1, sizeof(*socket));
    if (!socket) { sockets_udp_socket_drop_own(handle); return (ZOpen){NULL, ENOMEM, 0}; }
    socket->loop = loop;
    socket->socket = handle;
    if (!sockets_method_udp_socket_get_local_address(borrow(socket), &address, &error)) {
        int32_t code = zstd_socket_error(&error);
        sockets_udp_socket_drop_own(handle);
        free(socket);
        return (ZOpen){NULL, code, 0};
    }
    uint16_t actual = address.tag == SOCKETS_IP_SOCKET_ADDRESS_IPV4
        ? address.val.ipv4.port : address.val.ipv6.port;
    return (ZOpen){socket, 0, actual};
}

int32_t zstd_udp_send_begin(ZUdp *socket, const uint8_t *host, uintptr_t host_length,
                            uint16_t port, const uint8_t *source, uintptr_t length) {
    if (!socket || socket->send_pending || (!source && length)) return Z_INVALID;
    sockets_ip_socket_address_t address = {0};
    if (!zstd_socket_address(host, host_length, port, &address)) return Z_INVALID;
    if (socket->send_wait) { zstd_wasi_waitable_unregister(socket->send_wait); socket->send_wait = NULL; }
    if (socket->send_task) { wasip3_subtask_drop(socket->send_task); socket->send_task = 0; }
    socket->send_args = (sockets_method_udp_socket_send_args_t){
        borrow(socket), {(uint8_t *)source, length}, {true, address}};
    socket->sent = length;
    socket->send_checked = false;
    uint32_t status = sockets_method_udp_socket_send(&socket->send_args, &socket->send_result);
    if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_STARTED) {
        socket->send_pending = true;
        socket->send_task = WASIP3_SUBTASK_HANDLE(status);
        socket->send_wait = zstd_wasi_waitable_register(socket->loop, socket->send_task,
            WASIP3_EVENT_SUBTASK, sent, cancel_send, socket);
        if (!socket->send_wait) abort();
    } else if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_RETURNED) {
        socket->send_event = WASIP3_SUBTASK_RETURNED;
    } else return EIO;
    return 0;
}

ZIo zstd_udp_send_status(ZUdp *socket) {
    if (socket->send_pending) return (ZIo){0, Z_PENDING, 0};
    if (!socket->send_checked) {
        socket->send_code = socket->send_event == WASIP3_SUBTASK_RETURNED
            ? socket->send_result.is_err ? zstd_socket_error(&socket->send_result.val.err) : 0
            : Z_CANCELLED;
        socket->send_checked = true;
    }
    return (ZIo){socket->send_code ? 0 : socket->sent, socket->send_code, 0};
}

int32_t zstd_udp_send_cancel(ZUdp *socket) {
    if (!socket->send_pending) return 0;
    zstd_wasi_waitable_detach(socket->send_wait);
    uint32_t status = wasip3_subtask_cancel(socket->send_task);
    if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_STARTED_CANCELLED) {
        zstd_wasi_waitable_rejoin(socket->send_wait);
        return 0;
    }
    sent(socket, WASIP3_SUBTASK_STATE(status));
    return 0;
}

int32_t zstd_udp_receive_begin(ZUdp *socket, uint8_t *target, uintptr_t capacity) {
    if (!socket || socket->receive_pending || !target || !capacity) return Z_INVALID;
    if (socket->receive_wait) {
        zstd_wasi_waitable_unregister(socket->receive_wait);
        socket->receive_wait = NULL;
    }
    if (socket->receive_task) { wasip3_subtask_drop(socket->receive_task); socket->receive_task = 0; }
    socket->target = target;
    socket->capacity = capacity;
    socket->receive_checked = false;
    uint32_t status = sockets_method_udp_socket_receive(borrow(socket), &socket->receive_result);
    if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_STARTED) {
        socket->receive_pending = true;
        socket->receive_task = WASIP3_SUBTASK_HANDLE(status);
        socket->receive_wait = zstd_wasi_waitable_register(socket->loop, socket->receive_task,
            WASIP3_EVENT_SUBTASK, received, cancel_receive, socket);
        if (!socket->receive_wait) abort();
    } else if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_RETURNED) {
        socket->receive_event = WASIP3_SUBTASK_RETURNED;
    } else return EIO;
    return 0;
}

static size_t sender_text(sockets_ip_socket_address_t *address, uint8_t *output,
                          size_t capacity, uint16_t *port) {
    uint8_t bytes[16];
    int family;
    if (address->tag == SOCKETS_IP_SOCKET_ADDRESS_IPV4) {
        sockets_ipv4_address_t ip = address->val.ipv4.address;
        bytes[0] = ip.f0; bytes[1] = ip.f1; bytes[2] = ip.f2; bytes[3] = ip.f3;
        *port = address->val.ipv4.port;
        family = AF_INET;
    } else {
        sockets_ipv6_address_t ip = address->val.ipv6.address;
        uint16_t parts[8] = {ip.f0, ip.f1, ip.f2, ip.f3, ip.f4, ip.f5, ip.f6, ip.f7};
        for (size_t i = 0; i < 8; ++i) { bytes[i * 2] = parts[i] >> 8; bytes[i * 2 + 1] = parts[i]; }
        *port = address->val.ipv6.port;
        family = AF_INET6;
    }
    char text[64];
    if (!inet_ntop(family, bytes, text, sizeof(text))) return 0;
    size_t length = strlen(text);
    if (length <= capacity) memcpy(output, text, length);
    return length;
}

ZReceive zstd_udp_receive_status(ZUdp *socket, uint8_t *sender, uintptr_t capacity) {
    if (socket->receive_pending) return (ZReceive){0, 0, Z_PENDING, 0, 0};
    if (socket->receive_checked) return (ZReceive){0, 0, socket->receive_code, 0, 0};
    socket->receive_checked = true;
    if (socket->receive_event != WASIP3_SUBTASK_RETURNED)
        return (ZReceive){0, 0, socket->receive_code = Z_CANCELLED, 0, 0};
    if (socket->receive_result.is_err)
        return (ZReceive){0, 0,
            socket->receive_code = zstd_socket_error(&socket->receive_result.val.err), 0, 0};
    sockets_tuple2_list_u8_ip_socket_address_t *value = &socket->receive_result.val.ok;
    size_t count = value->f0.len < socket->capacity ? value->f0.len : socket->capacity;
    memcpy(socket->target, value->f0.ptr, count);
    uint16_t port = 0;
    size_t sender_length = sender_text(&value->f1, sender, capacity, &port);
    int32_t code = sender_length > capacity || !sender_length ? Z_INVALID : 0;
    ZReceive result = {count, sender_length, code, port, value->f0.len > socket->capacity};
    sockets_result_tuple2_list_u8_ip_socket_address_error_code_free(&socket->receive_result);
    socket->receive_code = code;
    return result;
}

int32_t zstd_udp_receive_cancel(ZUdp *socket) {
    if (!socket->receive_pending) return 0;
    zstd_wasi_waitable_detach(socket->receive_wait);
    uint32_t status = wasip3_subtask_cancel(socket->receive_task);
    if (WASIP3_SUBTASK_STATE(status) == WASIP3_SUBTASK_STARTED_CANCELLED) {
        zstd_wasi_waitable_rejoin(socket->receive_wait);
        return 0;
    }
    received(socket, WASIP3_SUBTASK_STATE(status));
    return 0;
}

int32_t zstd_udp_close(ZUdp *socket) {
    if (!socket) return EINVAL;
    if (socket->send_pending || socket->receive_pending) return EBUSY;
    zstd_wasi_waitable_unregister(socket->send_wait);
    zstd_wasi_waitable_unregister(socket->receive_wait);
    if (socket->send_task) wasip3_subtask_drop(socket->send_task);
    if (socket->receive_task) wasip3_subtask_drop(socket->receive_task);
    if (!socket->receive_checked && socket->receive_event == WASIP3_SUBTASK_RETURNED)
        sockets_result_tuple2_list_u8_ip_socket_address_error_code_free(&socket->receive_result);
    sockets_udp_socket_drop_own(socket->socket);
    free(socket);
    return 0;
}
