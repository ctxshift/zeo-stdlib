#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "include/uv.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "userenv.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#endif

typedef struct {
    uv_loop_t loop;
    uv_timer_t timer;
    uv_timer_t borrowed_timer;
    uv_tcp_t server;
    uv_tcp_t client;
    uv_tcp_t accepted;
    uv_connect_t connect;
    uint8_t *borrowed;
    int timer_fired;
    int connected;
    int accepted_connection;
    int drained;
    int failure;
} Probe;

typedef struct {
    void *handle;
    int32_t code;
} ProbeOpen;

static void on_close(uv_handle_t *handle) {
    Probe *probe = handle->data;
    if (handle == (uv_handle_t *)&probe->borrowed_timer)
        probe->drained = 1;
}

static void close_failed_handle(uv_handle_t *handle, void *arg) {
    (void)arg;
    if (!uv_is_closing(handle)) uv_close(handle, NULL);
}

static void on_timer(uv_timer_t *timer) {
    Probe *probe = timer->data;
    probe->timer_fired = 1;
    uv_close((uv_handle_t *)timer, on_close);
}

static void on_borrowed_timer(uv_timer_t *timer) {
    Probe *probe = timer->data;
    if (probe->borrowed != NULL)
        probe->borrowed[0] = 42;
    uv_close((uv_handle_t *)timer, on_close);
}

static void on_connect(uv_connect_t *connect, int status) {
    Probe *probe = connect->data;
    if (status < 0)
        probe->failure = status;
    else
        probe->connected = 1;
    uv_close((uv_handle_t *)&probe->client, on_close);
}

static void on_connection(uv_stream_t *server, int status) {
    Probe *probe = server->data;
    if (status < 0 || uv_accept(server, (uv_stream_t *)&probe->accepted) < 0)
        probe->failure = status < 0 ? status : UV_EIO;
    else
        probe->accepted_connection = 1;
    uv_close((uv_handle_t *)&probe->accepted, on_close);
    uv_close((uv_handle_t *)&probe->server, on_close);
}

ProbeOpen zstd_probe_open(void) {
    Probe *probe = calloc(1, sizeof(*probe));
    if (probe == NULL)
        return (ProbeOpen){ NULL, ENOMEM };
    int code = uv_loop_init(&probe->loop);
    if (code < 0) {
        free(probe);
        return (ProbeOpen){ NULL, code };
    }
    struct sockaddr_in address;
    int length = sizeof(address);
    if ((code = uv_timer_init(&probe->loop, &probe->timer)) < 0) goto fail;
    probe->timer.data = probe;
    if ((code = uv_timer_init(&probe->loop, &probe->borrowed_timer)) < 0) goto fail;
    probe->borrowed_timer.data = probe;
    if ((code = uv_tcp_init(&probe->loop, &probe->server)) < 0) goto fail;
    probe->server.data = probe;
    if ((code = uv_tcp_init(&probe->loop, &probe->client)) < 0) goto fail;
    probe->client.data = probe;
    if ((code = uv_tcp_init(&probe->loop, &probe->accepted)) < 0) goto fail;
    probe->accepted.data = probe;
    probe->connect.data = probe;
    if ((code = uv_ip4_addr("127.0.0.1", 0, &address)) < 0 ||
        (code = uv_tcp_bind(&probe->server, (const struct sockaddr *)&address, 0)) < 0 ||
        (code = uv_listen((uv_stream_t *)&probe->server, 1, on_connection)) < 0 ||
        (code = uv_tcp_getsockname(&probe->server, (struct sockaddr *)&address, &length)) < 0 ||
        (code = uv_tcp_connect(&probe->connect, &probe->client,
            (const struct sockaddr *)&address, on_connect)) < 0 ||
        (code = uv_timer_start(&probe->timer, on_timer, 5, 0)) < 0) {
fail:
        probe->failure = code;
        uv_walk(&probe->loop, close_failed_handle, NULL);
        while (uv_loop_alive(&probe->loop)) uv_run(&probe->loop, UV_RUN_NOWAIT);
        uv_loop_close(&probe->loop);
        free(probe);
        return (ProbeOpen){ NULL, code };
    }
    return (ProbeOpen){ probe, 0 };
}

int32_t zstd_probe_borrow(void *handle, uint8_t *bytes, uintptr_t length) {
    Probe *probe = handle;
    if (length == 0 || probe->borrowed != NULL) return UV_EINVAL;
    probe->borrowed = bytes;
    return uv_timer_start(&probe->borrowed_timer, on_borrowed_timer, 1000, 0);
}

int32_t zstd_probe_cancel(void *handle) {
    Probe *probe = handle;
    if (probe->borrowed == NULL) return UV_EINVAL;
    int code = uv_timer_stop(&probe->borrowed_timer);
    if (code < 0) return code;
    probe->borrowed = NULL;
    uv_close((uv_handle_t *)&probe->borrowed_timer, on_close);
    return 0;
}

int32_t zstd_probe_run_once(void *handle) {
    Probe *probe = handle;
    uv_run(&probe->loop, UV_RUN_ONCE);
    return probe->failure;
}

int32_t zstd_probe_drained(void *handle) { return ((Probe *)handle)->drained; }
int32_t zstd_probe_done(void *handle) {
    Probe *probe = handle;
    return probe->timer_fired && probe->connected && probe->accepted_connection &&
        probe->drained && !uv_loop_alive(&probe->loop);
}

int32_t zstd_probe_close(void *handle) {
    Probe *probe = handle;
    int code = uv_loop_close(&probe->loop);
    if (code == 0) free(probe);
    return code;
}
