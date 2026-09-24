#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "include/uv.h"
#define CURL_STATICLIB
#include "include/curl/curl.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "normaliz.lib")
#endif

typedef struct Probe Probe;
typedef struct {
    uv_poll_t poll;
    curl_socket_t socket;
    Probe *probe;
} CurlPoll;

struct Probe {
    uv_loop_t loop;
    uv_timer_t timer;
    uv_timer_t borrowed_timer;
    uv_tcp_t server;
    uv_tcp_t client;
    uv_tcp_t accepted;
    uv_connect_t connect;
    uv_tcp_t http_server;
    uv_tcp_t http_peer;
    uv_write_t http_write;
    uv_timer_t curl_timer;
    CURLM *multi;
    CURL *easy;
    char url[80];
    char request[1024];
    char response[4];
    size_t response_length;
    uint8_t *borrowed;
    int timer_fired;
    int connected;
    int accepted_connection;
    int drained;
    int curl_done;
    int failure;
};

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

static void on_http_write(uv_write_t *write, int status) {
    Probe *probe = write->data;
    if (status < 0) probe->failure = status;
    uv_close((uv_handle_t *)&probe->http_peer, on_close);
    uv_close((uv_handle_t *)&probe->http_server, on_close);
}

static void http_alloc(uv_handle_t *handle, size_t suggested, uv_buf_t *buffer) {
    Probe *probe = handle->data;
    (void)suggested;
    *buffer = uv_buf_init(probe->request, sizeof(probe->request));
}

static void on_http_read(uv_stream_t *stream, ssize_t count, const uv_buf_t *buffer) {
    Probe *probe = stream->data;
    (void)buffer;
    if (count > 0) {
        static char response[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK";
        uv_buf_t body = uv_buf_init(response, sizeof(response) - 1);
        uv_read_stop(stream);
        int code = uv_write(&probe->http_write, stream, &body, 1, on_http_write);
        if (code < 0) {
            probe->failure = code;
            uv_close((uv_handle_t *)&probe->http_peer, on_close);
            uv_close((uv_handle_t *)&probe->http_server, on_close);
        }
    } else if (count < 0) {
        probe->failure = (int)count;
        uv_close((uv_handle_t *)&probe->http_peer, on_close);
        uv_close((uv_handle_t *)&probe->http_server, on_close);
    }
}

static void on_http_connection(uv_stream_t *server, int status) {
    Probe *probe = server->data;
    if (status < 0 || uv_accept(server, (uv_stream_t *)&probe->http_peer) < 0) {
        probe->failure = status < 0 ? status : UV_EIO;
        return;
    }
    int code = uv_read_start((uv_stream_t *)&probe->http_peer, http_alloc, on_http_read);
    if (code < 0) probe->failure = code;
}

static size_t on_curl_write(char *bytes, size_t size, size_t count, void *data) {
    Probe *probe = data;
    size_t length = size * count;
    if (length > sizeof(probe->response) - probe->response_length) return 0;
    memcpy(probe->response + probe->response_length, bytes, length);
    probe->response_length += length;
    return length;
}

static void curl_finished(Probe *probe) {
    int queued;
    CURLMsg *message;
    while ((message = curl_multi_info_read(probe->multi, &queued)) != NULL) {
        if (message->msg != CURLMSG_DONE) continue;
        long status = 0;
        curl_easy_getinfo(message->easy_handle, CURLINFO_RESPONSE_CODE, &status);
        if (message->data.result != CURLE_OK || status != 200 ||
            probe->response_length != 2 || memcmp(probe->response, "OK", 2) != 0)
            probe->failure = -1;
        probe->curl_done = 1;
        curl_multi_remove_handle(probe->multi, message->easy_handle);
        curl_easy_cleanup(message->easy_handle);
        probe->easy = NULL;
        uv_timer_stop(&probe->curl_timer);
        uv_close((uv_handle_t *)&probe->curl_timer, on_close);
    }
}

static void on_curl_poll_close(uv_handle_t *handle) {
    CurlPoll *poll = handle->data;
    free(poll);
}

static void on_curl_poll(uv_poll_t *handle, int status, int events) {
    CurlPoll *poll = handle->data;
    int running;
    int action = 0;
    if (status < 0) poll->probe->failure = status;
    if (events & UV_READABLE) action |= CURL_CSELECT_IN;
    if (events & UV_WRITABLE) action |= CURL_CSELECT_OUT;
    curl_multi_socket_action(poll->probe->multi, poll->socket, action, &running);
    curl_finished(poll->probe);
}

static void on_curl_timeout(uv_timer_t *timer) {
    Probe *probe = timer->data;
    int running;
    curl_multi_socket_action(probe->multi, CURL_SOCKET_TIMEOUT, 0, &running);
    curl_finished(probe);
}

static int curl_timeout(CURLM *multi, long timeout, void *data) {
    Probe *probe = data;
    (void)multi;
    if (timeout < 0) return uv_timer_stop(&probe->curl_timer);
    return uv_timer_start(&probe->curl_timer, on_curl_timeout,
        timeout == 0 ? 1 : (uint64_t)timeout, 0);
}

static int curl_socket(CURL *easy, curl_socket_t socket, int action,
    void *data, void *socket_data) {
    Probe *probe = data;
    CurlPoll *poll = socket_data;
    (void)easy;
    if (action == CURL_POLL_REMOVE) {
        if (poll != NULL) {
            uv_poll_stop(&poll->poll);
            uv_close((uv_handle_t *)&poll->poll, on_curl_poll_close);
            curl_multi_assign(probe->multi, socket, NULL);
        }
        return 0;
    }
    if (poll == NULL) {
        poll = calloc(1, sizeof(*poll));
        if (poll == NULL) return -1;
        poll->socket = socket;
        poll->probe = probe;
        if (uv_poll_init_socket(&probe->loop, &poll->poll, socket) < 0) {
            free(poll);
            return -1;
        }
        poll->poll.data = poll;
        curl_multi_assign(probe->multi, socket, poll);
    }
    int events = 0;
    if (action != CURL_POLL_IN) events |= UV_WRITABLE;
    if (action != CURL_POLL_OUT) events |= UV_READABLE;
    return uv_poll_start(&poll->poll, events, on_curl_poll);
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
    if ((code = uv_tcp_init(&probe->loop, &probe->http_server)) < 0) goto fail;
    probe->http_server.data = probe;
    if ((code = uv_tcp_init(&probe->loop, &probe->http_peer)) < 0) goto fail;
    probe->http_peer.data = probe;
    probe->http_write.data = probe;
    if ((code = uv_timer_init(&probe->loop, &probe->curl_timer)) < 0) goto fail;
    probe->curl_timer.data = probe;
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
    if ((code = uv_ip4_addr("127.0.0.1", 0, &address)) < 0 ||
        (code = uv_tcp_bind(&probe->http_server, (const struct sockaddr *)&address, 0)) < 0 ||
        (code = uv_listen((uv_stream_t *)&probe->http_server, 1, on_http_connection)) < 0 ||
        (code = uv_tcp_getsockname(&probe->http_server,
            (struct sockaddr *)&address, &length)) < 0) {
        probe->failure = code;
        return (ProbeOpen){ probe, code };
    }
    snprintf(probe->url, sizeof(probe->url), "http://127.0.0.1:%u/",
        (unsigned)ntohs(address.sin_port));
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK ||
        (probe->multi = curl_multi_init()) == NULL ||
        (probe->easy = curl_easy_init()) == NULL) {
        probe->failure = -1;
        return (ProbeOpen){ probe, -1 };
    }
    curl_multi_setopt(probe->multi, CURLMOPT_SOCKETFUNCTION, curl_socket);
    curl_multi_setopt(probe->multi, CURLMOPT_SOCKETDATA, probe);
    curl_multi_setopt(probe->multi, CURLMOPT_TIMERFUNCTION, curl_timeout);
    curl_multi_setopt(probe->multi, CURLMOPT_TIMERDATA, probe);
    curl_easy_setopt(probe->easy, CURLOPT_URL, probe->url);
    curl_easy_setopt(probe->easy, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(probe->easy, CURLOPT_WRITEFUNCTION, on_curl_write);
    curl_easy_setopt(probe->easy, CURLOPT_WRITEDATA, probe);
    curl_easy_setopt(probe->easy, CURLOPT_TIMEOUT_MS, 2000L);
    curl_multi_add_handle(probe->multi, probe->easy);
    int running;
    curl_multi_socket_action(probe->multi, CURL_SOCKET_TIMEOUT, 0, &running);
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
        probe->drained && probe->curl_done && !uv_loop_alive(&probe->loop);
}

int32_t zstd_probe_close(void *handle) {
    Probe *probe = handle;
    int code = uv_loop_close(&probe->loop);
    if (code == 0) {
        curl_multi_cleanup(probe->multi);
        curl_global_cleanup();
        free(probe);
    }
    return code;
}
