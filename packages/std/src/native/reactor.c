#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "uv.h"
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <netdb.h>
#endif

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "userenv.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "ole32.lib")
#endif

enum { ZSTD_PENDING = 1, ZSTD_CANCELLED = -10000, ZSTD_INVALID = -10001 };
typedef struct ZLoop ZLoop;
typedef struct ZSocket ZSocket;
typedef struct ZTimer ZTimer;
typedef struct ZDns ZDns;
typedef struct ZUdp ZUdp;
struct ZLoop {
    uv_loop_t uv;
    uv_timer_t wake;
    size_t sockets;
    size_t timers;
    size_t dns_requests;
    int wake_closed;
    int closing;
};
struct ZTimer {
    uv_timer_t timer;
    ZLoop *loop;
    int status;
    int closed;
};
struct ZSocket {
    uv_tcp_t tcp;
    uv_connect_t connect;
    uv_write_t write;
    ZLoop *loop;
    uint8_t *read_buffer;
    size_t read_length;
    size_t read_count;
    size_t write_count;
    int read_status;
    int write_status;
    int connect_status;
    int accept_pending;
    int accept_error;
    int closed;
    int listening;
};
struct ZUdp {
    uv_udp_t udp;
    uv_udp_send_t send;
    ZLoop *loop;
    uint8_t *receive_buffer;
    size_t receive_capacity;
    size_t received;
    size_t sent;
    char sender[64];
    size_t sender_length;
    uint16_t sender_port;
    int receive_status;
    int send_status;
    int truncated;
    int closed;
};
struct ZDns {
    uv_getaddrinfo_t request;
    ZLoop *loop;
    struct addrinfo *results;
    struct addrinfo *next;
    int status;
    int complete;
    char name[254];
};
typedef struct { void *handle; int32_t code; uint16_t port; } ZOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } ZIo;
typedef struct { uintptr_t count; uintptr_t sender_length; int32_t code;
                 uint16_t sender_port; int32_t truncated; } ZUdpReceive;
typedef struct { uintptr_t count; int32_t family; int32_t code; } ZDnsEntry;
typedef struct { int64_t seconds; int32_t nanoseconds; int32_t code; } ZUtcNow;

uint64_t zstd_time_monotonic_ns(void) { return uv_hrtime(); }
ZUtcNow zstd_time_utc_now(void) {
    uv_timeval64_t value;
    int code = uv_gettimeofday(&value);
    if (code < 0) return (ZUtcNow){0, 0, code};
    return (ZUtcNow){value.tv_sec, (int32_t)(value.tv_usec * 1000), 0};
}

static void on_wake(uv_timer_t *timer) { (void)timer; }
static void on_wake_close(uv_handle_t *handle) {
    ZLoop *loop = handle->data;
    loop->wake_closed = 1;
}
static void on_socket_close(uv_handle_t *handle) {
    ZSocket *socket = handle->data;
    socket->closed = 1;
}
static void on_udp_close(uv_handle_t *handle) {
    ZUdp *socket = handle->data;
    socket->closed = 1;
}
static void on_timer_close(uv_handle_t *handle) {
    ZTimer *timer = handle->data;
    timer->closed = 1;
}

ZOpen zstd_loop_open(void) {
    ZLoop *loop = calloc(1, sizeof(*loop));
    if (!loop) return (ZOpen){NULL, ENOMEM, 0};
    int code = uv_loop_init(&loop->uv);
    if (code < 0) { free(loop); return (ZOpen){NULL, code, 0}; }
    code = uv_timer_init(&loop->uv, &loop->wake);
    if (code < 0) { uv_loop_close(&loop->uv); free(loop); return (ZOpen){NULL, code, 0}; }
    loop->wake.data = loop;
    return (ZOpen){loop, 0, 0};
}

int32_t zstd_loop_wait(ZLoop *loop, uint64_t maximum_ms) {
    if (loop->closing) return UV_ECANCELED;
    if (maximum_ms == 0) { uv_run(&loop->uv, UV_RUN_NOWAIT); return 0; }
    int code = uv_timer_start(&loop->wake, on_wake, maximum_ms, 0);
    if (code < 0) return code;
    uv_run(&loop->uv, UV_RUN_ONCE);
    uv_timer_stop(&loop->wake);
    return 0;
}

uint64_t zstd_loop_now(ZLoop *loop) { uv_update_time(&loop->uv); return uv_now(&loop->uv); }
uint64_t zstd_loop_poll_time(ZLoop *loop) { return uv_now(&loop->uv); }

static void close_loop_handle(uv_handle_t *handle, void *unused) {
    (void)unused;
    if (uv_is_closing(handle)) return;
    ZLoop *loop = handle->loop->data;
    if (handle == (uv_handle_t *)&loop->wake)
        uv_close(handle, on_wake_close);
    else if (handle->type == UV_TIMER)
        uv_close(handle, on_timer_close);
    else if (handle->type == UV_UDP)
        uv_close(handle, on_udp_close);
    else
        uv_close(handle, on_socket_close);
}

int32_t zstd_loop_close(ZLoop *loop) {
    loop->closing = 1;
    loop->uv.data = loop;
    uv_walk(&loop->uv, close_loop_handle, NULL);
    while (uv_loop_alive(&loop->uv)) uv_run(&loop->uv, UV_RUN_ONCE);
    int code = uv_loop_close(&loop->uv);
    if (code == 0 && loop->sockets == 0 && loop->timers == 0 && loop->dns_requests == 0) free(loop);
    return code;
}

static void on_sleep(uv_timer_t *handle) {
    ZTimer *timer = handle->data;
    timer->status = 0;
    uv_close((uv_handle_t *)handle, on_timer_close);
}

ZOpen zstd_timer_start(ZLoop *loop, uint64_t milliseconds) {
    if (loop->closing) return (ZOpen){NULL, UV_ECANCELED, 0};
    ZTimer *timer = calloc(1, sizeof(*timer));
    if (!timer) return (ZOpen){NULL, ENOMEM, 0};
    int code = uv_timer_init(&loop->uv, &timer->timer);
    if (code < 0) { free(timer); return (ZOpen){NULL, code, 0}; }
    timer->timer.data = timer;
    timer->loop = loop;
    timer->status = ZSTD_PENDING;
    loop->timers++;
    code = uv_timer_start(&timer->timer, on_sleep, milliseconds, 0);
    if (code < 0) {
        uv_close((uv_handle_t *)&timer->timer, on_timer_close);
        while (!timer->closed) uv_run(&loop->uv, UV_RUN_ONCE);
        loop->timers--;
        free(timer);
        return (ZOpen){NULL, code, 0};
    }
    return (ZOpen){timer, 0, 0};
}

int32_t zstd_timer_status(ZTimer *timer) {
    return timer->closed ? timer->status : ZSTD_PENDING;
}
int32_t zstd_timer_cancel(ZTimer *timer) {
    if (timer->status != ZSTD_PENDING) return 0;
    int code = uv_timer_stop(&timer->timer);
    if (code < 0) return code;
    timer->status = ZSTD_CANCELLED;
    uv_close((uv_handle_t *)&timer->timer, on_timer_close);
    return 0;
}
int32_t zstd_timer_release(ZTimer *timer) {
    if (!timer->closed) return UV_EBUSY;
    ZLoop *loop = timer->loop;
    loop->timers--;
    free(timer);
    if (loop->closing && loop->timers == 0 && loop->sockets == 0 && loop->dns_requests == 0) free(loop);
    return 0;
}

static int address(const uint8_t *host, uintptr_t length, uint16_t port,
                   struct sockaddr_storage *result) {
    if (length == 0 || length > 63 || memchr(host, 0, (size_t)length)) return ZSTD_INVALID;
    char name[64];
    memcpy(name, host, (size_t)length);
    name[length] = 0;
    int code = strchr(name, ':')
        ? uv_ip6_addr(name, port, (struct sockaddr_in6 *)result)
        : uv_ip4_addr(name, port, (struct sockaddr_in *)result);
    return code == 0 ? 0 : ZSTD_INVALID;
}

static ZOpen socket_new(ZLoop *loop) {
    if (loop->closing) return (ZOpen){NULL, UV_ECANCELED, 0};
    ZSocket *socket = calloc(1, sizeof(*socket));
    if (!socket) return (ZOpen){NULL, ENOMEM, 0};
    int code = uv_tcp_init(&loop->uv, &socket->tcp);
    if (code < 0) { free(socket); return (ZOpen){NULL, code, 0}; }
    socket->tcp.data = socket;
    socket->connect.data = socket;
    socket->write.data = socket;
    socket->loop = loop;
    loop->sockets++;
    return (ZOpen){socket, 0, 0};
}

static void on_connection(uv_stream_t *stream, int status) {
    ZSocket *listener = stream->data;
    if (status < 0) listener->accept_error = status;
    else listener->accept_pending++;
}

ZOpen zstd_tcp_listen(ZLoop *loop, const uint8_t *host, uintptr_t length,
                      uint16_t port, int32_t backlog) {
    struct sockaddr_storage addr;
    int code = address(host, length, port, &addr);
    if (code < 0) return (ZOpen){NULL, code, 0};
    ZOpen opened = socket_new(loop);
    if (opened.code != 0) return opened;
    ZSocket *socket = opened.handle;
    code = uv_tcp_bind(&socket->tcp, (const struct sockaddr *)&addr, 0);
    if (code == 0) code = uv_listen((uv_stream_t *)&socket->tcp, backlog, on_connection);
    if (code != 0) {
        uv_close((uv_handle_t *)&socket->tcp, on_socket_close);
        while (!socket->closed) uv_run(&loop->uv, UV_RUN_ONCE);
        loop->sockets--;
        free(socket);
        return (ZOpen){NULL, code, 0};
    }
    socket->listening = 1;
    int name_length = sizeof(addr);
    code = uv_tcp_getsockname(&socket->tcp, (struct sockaddr *)&addr, &name_length);
    if (code == 0) {
        if (addr.ss_family == AF_INET)
            opened.port = ntohs(((struct sockaddr_in *)&addr)->sin_port);
        else
            opened.port = ntohs(((struct sockaddr_in6 *)&addr)->sin6_port);
    }
    return opened;
}

ZOpen zstd_tcp_accept(ZSocket *listener) {
    if (listener->loop->closing) return (ZOpen){NULL, UV_ECANCELED, 0};
    if (!listener->listening) return (ZOpen){NULL, ZSTD_INVALID, 0};
    if (listener->accept_error) return (ZOpen){NULL, listener->accept_error, 0};
    if (listener->accept_pending == 0) return (ZOpen){NULL, ZSTD_PENDING, 0};
    ZOpen opened = socket_new(listener->loop);
    if (opened.code != 0) return opened;
    ZSocket *socket = opened.handle;
    int code = uv_accept((uv_stream_t *)&listener->tcp, (uv_stream_t *)&socket->tcp);
    if (code == 0) { listener->accept_pending--; return opened; }
    uv_close((uv_handle_t *)&socket->tcp, on_socket_close);
    while (!socket->closed) uv_run(&listener->loop->uv, UV_RUN_ONCE);
    listener->loop->sockets--;
    free(socket);
    return (ZOpen){NULL, code, 0};
}

static void on_connect(uv_connect_t *request, int status) {
    ZSocket *socket = request->data;
    socket->connect_status = status;
}

ZOpen zstd_tcp_connect(ZLoop *loop, const uint8_t *host, uintptr_t length, uint16_t port) {
    struct sockaddr_storage addr;
    int code = address(host, length, port, &addr);
    if (code < 0) return (ZOpen){NULL, code, 0};
    ZOpen opened = socket_new(loop);
    if (opened.code != 0) return opened;
    ZSocket *socket = opened.handle;
    socket->connect_status = ZSTD_PENDING;
    code = uv_tcp_connect(&socket->connect, &socket->tcp,
                          (const struct sockaddr *)&addr, on_connect);
    if (code != 0) {
        uv_close((uv_handle_t *)&socket->tcp, on_socket_close);
        while (!socket->closed) uv_run(&loop->uv, UV_RUN_ONCE);
        loop->sockets--;
        free(socket);
        return (ZOpen){NULL, code, 0};
    }
    return opened;
}

int32_t zstd_tcp_connect_status(ZSocket *socket) { return socket->connect_status; }
int32_t zstd_tcp_connect_cancel(ZSocket *socket) {
    if (socket->connect_status == ZSTD_PENDING) (void)uv_cancel((uv_req_t *)&socket->connect);
    return 0;
}

static void read_alloc(uv_handle_t *handle, size_t suggested, uv_buf_t *result) {
    ZSocket *socket = handle->data;
    (void)suggested;
    *result = uv_buf_init((char *)socket->read_buffer, (unsigned int)socket->read_length);
}
static void on_read(uv_stream_t *stream, ssize_t count, const uv_buf_t *buffer) {
    ZSocket *socket = stream->data;
    (void)buffer;
    if (count == 0) return;
    socket->read_status = count < 0 ? (int)count : 0;
    socket->read_count = count < 0 ? 0 : (size_t)count;
    uv_read_stop(stream);
    socket->read_buffer = NULL;
}

int32_t zstd_tcp_read_begin(ZSocket *socket, uint8_t *target, uintptr_t length) {
    if (socket->loop->closing || socket->read_status == ZSTD_PENDING || length == 0 || length > UINT_MAX)
        return ZSTD_INVALID;
    socket->read_buffer = target;
    socket->read_length = (size_t)length;
    socket->read_count = 0;
    socket->read_status = ZSTD_PENDING;
    int code = uv_read_start((uv_stream_t *)&socket->tcp, read_alloc, on_read);
    if (code < 0) { socket->read_buffer = NULL; socket->read_status = code; }
    return code;
}
ZIo zstd_tcp_read_status(ZSocket *socket) {
    return (ZIo){socket->read_count, socket->read_status,
                 socket->read_status == UV_EOF ? 1 : 0};
}
int32_t zstd_tcp_read_cancel(ZSocket *socket) {
    if (socket->read_status != ZSTD_PENDING) return 0;
    int code = uv_read_stop((uv_stream_t *)&socket->tcp);
    if (code < 0) return code;
    socket->read_buffer = NULL;
    socket->read_status = ZSTD_CANCELLED;
    return 0;
}

static void on_write(uv_write_t *request, int status) {
    ZSocket *socket = request->data;
    socket->write_status = status;
}
int32_t zstd_tcp_write_begin(ZSocket *socket, uint8_t *source, uintptr_t length) {
    if (socket->loop->closing || socket->write_status == ZSTD_PENDING || length == 0 || length > UINT_MAX)
        return ZSTD_INVALID;
    socket->write_count = (size_t)length;
    socket->write_status = ZSTD_PENDING;
    uv_buf_t buffer = uv_buf_init((char *)source, (unsigned int)length);
    int code = uv_write(&socket->write, (uv_stream_t *)&socket->tcp, &buffer, 1, on_write);
    if (code < 0) socket->write_status = code;
    return code;
}
ZIo zstd_tcp_write_status(ZSocket *socket) {
    return (ZIo){socket->write_status == 0 ? socket->write_count : 0,
                 socket->write_status, 0};
}
int32_t zstd_tcp_write_cancel(ZSocket *socket) {
    if (socket->write_status != ZSTD_PENDING) return 0;
    /* A write may already be in progress. Its callback still owns the buffer. */
    (void)uv_cancel((uv_req_t *)&socket->write);
    return 0;
}

int32_t zstd_tcp_close(ZSocket *socket) {
    ZLoop *loop = socket->loop;
    if (socket->read_status == ZSTD_PENDING || socket->write_status == ZSTD_PENDING)
        return UV_EBUSY;
    if (!loop->closing) {
        uv_close((uv_handle_t *)&socket->tcp, on_socket_close);
        while (!socket->closed) uv_run(&loop->uv, UV_RUN_ONCE);
    }
    loop->sockets--;
    free(socket);
    if (loop->closing && loop->sockets == 0 && loop->timers == 0 && loop->dns_requests == 0) free(loop);
    return 0;
}

static ZOpen udp_new(ZLoop *loop) {
    if (loop->closing) return (ZOpen){NULL, UV_ECANCELED, 0};
    ZUdp *socket = calloc(1, sizeof(*socket));
    if (!socket) return (ZOpen){NULL, UV_ENOMEM, 0};
    int code = uv_udp_init(&loop->uv, &socket->udp);
    if (code < 0) { free(socket); return (ZOpen){NULL, code, 0}; }
    socket->udp.data = socket;
    socket->send.data = socket;
    socket->loop = loop;
    loop->sockets++;
    return (ZOpen){socket, 0, 0};
}

ZOpen zstd_udp_bind(ZLoop *loop, const uint8_t *host, uintptr_t length, uint16_t port) {
    struct sockaddr_storage addr;
    int code = address(host, length, port, &addr);
    if (code < 0) return (ZOpen){NULL, code, 0};
    ZOpen opened = udp_new(loop);
    if (opened.code != 0) return opened;
    ZUdp *socket = opened.handle;
    code = uv_udp_bind(&socket->udp, (const struct sockaddr *)&addr, 0);
    if (code == 0) {
        int name_length = sizeof(addr);
        code = uv_udp_getsockname(&socket->udp, (struct sockaddr *)&addr, &name_length);
        if (code == 0) opened.port = addr.ss_family == AF_INET
            ? ntohs(((struct sockaddr_in *)&addr)->sin_port)
            : ntohs(((struct sockaddr_in6 *)&addr)->sin6_port);
    }
    if (code == 0) return opened;
    uv_close((uv_handle_t *)&socket->udp, on_udp_close);
    while (!socket->closed) uv_run(&loop->uv, UV_RUN_ONCE);
    loop->sockets--;
    free(socket);
    return (ZOpen){NULL, code, 0};
}

static void on_udp_send(uv_udp_send_t *request, int status) {
    ZUdp *socket = request->data;
    socket->send_status = status;
}

int32_t zstd_udp_send_begin(ZUdp *socket, const uint8_t *host, uintptr_t host_length,
                            uint16_t port, uint8_t *source, uintptr_t length) {
    if (socket->loop->closing || socket->send_status == ZSTD_PENDING ||
        length > UINT_MAX) return ZSTD_INVALID;
    struct sockaddr_storage addr;
    int code = address(host, host_length, port, &addr);
    if (code < 0) return code;
    socket->sent = (size_t)length;
    socket->send_status = ZSTD_PENDING;
    uv_buf_t buffer = uv_buf_init((char *)source, (unsigned int)length);
    code = uv_udp_send(&socket->send, &socket->udp, &buffer, 1,
                       (const struct sockaddr *)&addr, on_udp_send);
    if (code < 0) socket->send_status = code;
    return code;
}
ZIo zstd_udp_send_status(ZUdp *socket) {
    return (ZIo){socket->send_status == 0 ? socket->sent : 0, socket->send_status, 0};
}
int32_t zstd_udp_send_cancel(ZUdp *socket) {
    if (socket->send_status != ZSTD_PENDING) return 0;
    /* The caller retains its buffer until the callback completes. */
    (void)uv_cancel((uv_req_t *)&socket->send);
    return 0;
}

static void udp_alloc(uv_handle_t *handle, size_t suggested, uv_buf_t *result) {
    ZUdp *socket = handle->data;
    (void)suggested;
    *result = uv_buf_init((char *)socket->receive_buffer,
                          (unsigned int)socket->receive_capacity);
}
static void on_udp_receive(uv_udp_t *handle, ssize_t count, const uv_buf_t *buffer,
                           const struct sockaddr *from, unsigned flags) {
    ZUdp *socket = handle->data;
    (void)buffer;
    if (count == 0 && !from) return;
    socket->receive_status = count < 0 ? (int)count : 0;
    socket->received = count < 0 ? 0 : (size_t)count;
    socket->truncated = (flags & UV_UDP_PARTIAL) != 0;
    socket->sender_length = 0;
    socket->sender_port = 0;
    if (from && count >= 0) {
        int code;
        if (from->sa_family == AF_INET) {
            const struct sockaddr_in *ipv4 = (const struct sockaddr_in *)from;
            code = uv_ip4_name(ipv4, socket->sender, sizeof(socket->sender));
            socket->sender_port = ntohs(ipv4->sin_port);
        } else {
            const struct sockaddr_in6 *ipv6 = (const struct sockaddr_in6 *)from;
            code = uv_ip6_name(ipv6, socket->sender, sizeof(socket->sender));
            socket->sender_port = ntohs(ipv6->sin6_port);
        }
        if (code < 0) socket->receive_status = code;
        else socket->sender_length = strlen(socket->sender);
    }
    uv_udp_recv_stop(handle);
    socket->receive_buffer = NULL;
}
int32_t zstd_udp_receive_begin(ZUdp *socket, uint8_t *target, uintptr_t capacity) {
    if (socket->loop->closing || socket->receive_status == ZSTD_PENDING ||
        !target || capacity == 0 || capacity > UINT_MAX) return ZSTD_INVALID;
    socket->receive_buffer = target;
    socket->receive_capacity = (size_t)capacity;
    socket->receive_status = ZSTD_PENDING;
    socket->received = 0;
    int code = uv_udp_recv_start(&socket->udp, udp_alloc, on_udp_receive);
    if (code < 0) { socket->receive_buffer = NULL; socket->receive_status = code; }
    return code;
}
ZUdpReceive zstd_udp_receive_status(ZUdp *socket, uint8_t *sender, uintptr_t capacity) {
    if (socket->receive_status == 0 && socket->sender_length > capacity)
        return (ZUdpReceive){socket->received, socket->sender_length,
                             ZSTD_INVALID, socket->sender_port, socket->truncated};
    if (socket->receive_status == 0 && socket->sender_length)
        memcpy(sender, socket->sender, socket->sender_length);
    return (ZUdpReceive){socket->received, socket->sender_length,
                         socket->receive_status, socket->sender_port, socket->truncated};
}
int32_t zstd_udp_receive_cancel(ZUdp *socket) {
    if (socket->receive_status != ZSTD_PENDING) return 0;
    int code = uv_udp_recv_stop(&socket->udp);
    if (code < 0) return code;
    socket->receive_buffer = NULL;
    socket->receive_status = ZSTD_CANCELLED;
    return 0;
}
int32_t zstd_udp_close(ZUdp *socket) {
    ZLoop *loop = socket->loop;
    if (socket->receive_status == ZSTD_PENDING || socket->send_status == ZSTD_PENDING)
        return UV_EBUSY;
    if (!loop->closing) {
        uv_close((uv_handle_t *)&socket->udp, on_udp_close);
        while (!socket->closed) uv_run(&loop->uv, UV_RUN_ONCE);
    }
    loop->sockets--;
    free(socket);
    if (loop->closing && loop->sockets == 0 && loop->timers == 0 && loop->dns_requests == 0)
        free(loop);
    return 0;
}

static void on_resolve(uv_getaddrinfo_t *request, int status, struct addrinfo *results) {
    ZDns *dns = request->data;
    dns->status = status;
    dns->results = results;
    dns->next = results;
    dns->complete = 1;
}

ZOpen zstd_dns_start(ZLoop *loop, const uint8_t *name, uintptr_t length) {
    if (loop->closing) return (ZOpen){NULL, UV_ECANCELED, 0};
    if (!name || length == 0 || length > 253 || memchr(name, 0, (size_t)length))
        return (ZOpen){NULL, ZSTD_INVALID, 0};
    ZDns *dns = calloc(1, sizeof(*dns));
    if (!dns) return (ZOpen){NULL, UV_ENOMEM, 0};
    memcpy(dns->name, name, (size_t)length);
    dns->name[length] = 0;
    dns->loop = loop;
    dns->status = ZSTD_PENDING;
    dns->request.data = dns;
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int code = uv_getaddrinfo(&loop->uv, &dns->request, on_resolve,
                              dns->name, NULL, &hints);
    if (code < 0) { free(dns); return (ZOpen){NULL, code, 0}; }
    loop->dns_requests++;
    return (ZOpen){dns, 0, 0};
}

int32_t zstd_dns_status(ZDns *dns) { return dns->complete ? dns->status : ZSTD_PENDING; }
int32_t zstd_dns_cancel(ZDns *dns) {
    if (dns->complete) return 0;
    int code = uv_cancel((uv_req_t *)&dns->request);
    return code == UV_EBUSY ? 0 : code;
}

ZDnsEntry zstd_dns_next(ZDns *dns, uint8_t *target, uintptr_t capacity) {
    if (!dns->complete || dns->status != 0 || !target)
        return (ZDnsEntry){0, 0, UV_EINVAL};
    struct addrinfo *next = dns->next;
    while (next && next->ai_family != AF_INET && next->ai_family != AF_INET6)
        next = next->ai_next;
    if (!next) { dns->next = NULL; return (ZDnsEntry){0, 0, 1}; }
    char address[64];
    int code = next->ai_family == AF_INET
        ? uv_ip4_name((const struct sockaddr_in *)next->ai_addr, address, sizeof(address))
        : uv_ip6_name((const struct sockaddr_in6 *)next->ai_addr, address, sizeof(address));
    if (code < 0) return (ZDnsEntry){0, 0, code};
    size_t count = strlen(address);
    if (count > capacity) return (ZDnsEntry){(uintptr_t)count, 0, 2};
    memcpy(target, address, count);
    dns->next = next->ai_next;
    return (ZDnsEntry){(uintptr_t)count, next->ai_family == AF_INET ? 4 : 6, 0};
}

int32_t zstd_dns_release(ZDns *dns) {
    if (!dns->complete) return UV_EBUSY;
    if (dns->results) uv_freeaddrinfo(dns->results);
    ZLoop *loop = dns->loop;
    loop->dns_requests--;
    free(dns);
    if (loop->closing && loop->sockets == 0 && loop->timers == 0 && loop->dns_requests == 0)
        free(loop);
    return 0;
}
