#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "include/uv.h"
#define CURL_STATICLIB
#include "include/curl/curl.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
/* Satisfy the static libcurl dependencies for IPv6 resolution and SecTrust. */
__asm__(".linker_option \"-framework\", \"CoreFoundation\"\n"
        ".linker_option \"-framework\", \"CoreServices\"\n"
        ".linker_option \"-framework\", \"Security\"\n"
        ".linker_option \"-framework\", \"SystemConfiguration\"");
#endif

enum {
    HTTP_IO_CAPACITY = 65536,
    HTTP_TEXT_MAX = 4095,
    HTTP_HEADER_MAX = 8192,
    HTTP_MIN_URL_LENGTH = 9,
    HTTP_MIN_HEADER_LENGTH = 3,
    HTTP_MAX_REDIRECTS = 20,
    HTTP_SUCCESS_MIN = 200,
    HTTP_REDIRECT_MIN = 300,
    HTTP_REDIRECT_END = 400,
    HTTP_INVALID_INPUT = -1,
    HTTP_MULTI_ERROR_BASE = -10000,
    HTTP_SHARE_ERROR_BASE = -20000,
};

typedef struct Client Client;
typedef struct {
    uv_poll_t handle;
    curl_socket_t socket;
    Client *client;
} SocketPoll;

struct Client {
    uv_loop_t loop;
    uv_timer_t timer;
    CURLM *multi;
    CURL *easy;
    struct curl_slist *headers;
    unsigned char body[HTTP_IO_CAPACITY];
    unsigned char upload[HTTP_IO_CAPACITY];
    size_t upload_used;
    size_t upload_offset;
    int upload_eof;
    int upload_paused;
    int upload_enabled;
    int started;
    int redirects_enabled;
    size_t used;
    size_t offset;
    int headers_ready;
    int done;
    int result;
    int failure;
    int paused;
    long status;
    long version;
    char *url;
    char *ca_file;
    char *proxy;
    char *identity_path;
    char *identity_password;
    size_t identity_password_length;
};

typedef struct { void *handle; int32_t code; int32_t status; int32_t version; } HttpOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } HttpRead;

static void finished(Client *client) {
    int queued;
    CURLMsg *message;
    while ((message = curl_multi_info_read(client->multi, &queued)) != NULL) {
        if (message->msg != CURLMSG_DONE) continue;
        client->result = (int)message->data.result;
        client->done = 1;
        curl_easy_getinfo(client->easy, CURLINFO_RESPONSE_CODE, &client->status);
        curl_easy_getinfo(client->easy, CURLINFO_HTTP_VERSION, &client->version);
        curl_multi_remove_handle(client->multi, client->easy);
        uv_timer_stop(&client->timer);
    }
}

static void poll_closed(uv_handle_t *handle) {
    free(handle->data);
}

static void on_poll(uv_poll_t *handle, int status, int events) {
    SocketPoll *poll = handle->data;
    Client *client = poll->client;
    int running;
    int action = 0;
    if (events & UV_READABLE) action |= CURL_CSELECT_IN;
    if (events & UV_WRITABLE) action |= CURL_CSELECT_OUT;
    if (status < 0) action |= CURL_CSELECT_ERR;
    CURLMcode code = curl_multi_socket_action(client->multi, poll->socket, action, &running);
    if (code != CURLM_OK) client->failure = HTTP_MULTI_ERROR_BASE - (int)code;
    finished(client);
}

static void on_timeout(uv_timer_t *timer) {
    Client *client = timer->data;
    int running;
    CURLMcode code = curl_multi_socket_action(client->multi, CURL_SOCKET_TIMEOUT, 0, &running);
    if (code != CURLM_OK) client->failure = HTTP_MULTI_ERROR_BASE - (int)code;
    finished(client);
}

static int set_timeout(CURLM *multi, long timeout, void *data) {
    Client *client = data;
    (void)multi;
    if (timeout < 0) return uv_timer_stop(&client->timer);
    return uv_timer_start(&client->timer, on_timeout, timeout == 0 ? 1 : (uint64_t)timeout, 0);
}

static int set_socket(CURL *easy, curl_socket_t socket, int action,
                      void *data, void *socket_data) {
    Client *client = data;
    SocketPoll *poll = socket_data;
    (void)easy;
    if (action == CURL_POLL_REMOVE) {
        if (poll != NULL) {
            uv_poll_stop(&poll->handle);
            uv_close((uv_handle_t *)&poll->handle, poll_closed);
            curl_multi_assign(client->multi, socket, NULL);
        }
        return 0;
    }
    if (poll == NULL) {
        poll = calloc(1, sizeof(*poll));
        if (poll == NULL) return -1;
        poll->socket = socket;
        poll->client = client;
        if (uv_poll_init_socket(&client->loop, &poll->handle, socket) < 0) {
            free(poll);
            return -1;
        }
        poll->handle.data = poll;
        curl_multi_assign(client->multi, socket, poll);
    }
    int events = 0;
    if (action != CURL_POLL_IN) events |= UV_WRITABLE;
    if (action != CURL_POLL_OUT) events |= UV_READABLE;
    return uv_poll_start(&poll->handle, events, on_poll);
}

static size_t on_header(char *bytes, size_t size, size_t count, void *data) {
    Client *client = data;
    size_t length = size * count;
    if (length >= 5 && memcmp(bytes, "HTTP/", 5) == 0) client->headers_ready = 0;
    if (length == 2 && bytes[0] == '\r' && bytes[1] == '\n') {
        curl_easy_getinfo(client->easy, CURLINFO_RESPONSE_CODE, &client->status);
        if (client->status >= HTTP_SUCCESS_MIN &&
            !(client->redirects_enabled && client->status >= HTTP_REDIRECT_MIN &&
              client->status < HTTP_REDIRECT_END)) client->headers_ready = 1;
    }
    return length;
}

static size_t on_body(char *bytes, size_t size, size_t count, void *data) {
    Client *client = data;
    size_t length = size * count;
    if (length > sizeof(client->body) - client->used) {
        client->paused = 1;
        return CURL_WRITEFUNC_PAUSE;
    }
    memcpy(client->body + client->used, bytes, length);
    client->used += length;
    return length;
}

static size_t on_upload(char *bytes, size_t size, size_t count, void *data) {
    Client *client = data;
    size_t capacity = size * count;
    size_t available = client->upload_used - client->upload_offset;
    if (available > capacity) available = capacity;
    if (available > 0) {
        memcpy(bytes, client->upload + client->upload_offset, available);
        client->upload_offset += available;
        return available;
    }
    if (client->upload_eof) return 0;
    client->upload_paused = 1;
    return CURL_READFUNC_PAUSE;
}

static void close_handle(uv_handle_t *handle, void *arg) {
    (void)arg;
    if (!uv_is_closing(handle))
        uv_close(handle, handle->type == UV_POLL ? poll_closed : NULL);
}

int32_t zstd_http_close(void *handle) {
    Client *client = handle;
    if (client == NULL) return 0;
    if (client->easy != NULL) {
        if (client->started && !client->done && client->multi != NULL)
            curl_multi_remove_handle(client->multi, client->easy);
        curl_easy_cleanup(client->easy);
    }
    if (client->multi != NULL) curl_multi_cleanup(client->multi);
    curl_slist_free_all(client->headers);
    uv_walk(&client->loop, close_handle, NULL);
    while (uv_loop_alive(&client->loop)) uv_run(&client->loop, UV_RUN_NOWAIT);
    int code = uv_loop_close(&client->loop);
    free(client->url);
    free(client->ca_file);
    free(client->proxy);
    free(client->identity_path);
    if (client->identity_password != NULL) {
        volatile char *secret = client->identity_password;
        for (size_t i = 0; i < client->identity_password_length; i++) secret[i] = 0;
        free(client->identity_password);
    }
    free(client);
    curl_global_cleanup();
    return code;
}

HttpOpen zstd_http_begin(const uint8_t *url, uintptr_t length, int32_t timeout_ms,
                        const uint8_t *ca_file, uintptr_t ca_length,
                        int32_t force_http1, int32_t method) {
    HttpOpen fail = {NULL, HTTP_INVALID_INPUT, 0, 0};
    if (method < 0 || method > 6) return fail;
    if (url == NULL || length < HTTP_MIN_URL_LENGTH || length > HTTP_TEXT_MAX || timeout_ms <= 0 ||
        memcmp(url, "https://", 8) != 0 || memchr(url, 0, length) != NULL)
        return fail;
    if (ca_length > HTTP_TEXT_MAX || (ca_length > 0 &&
        (ca_file == NULL || memchr(ca_file, 0, ca_length) != NULL))) return fail;
    char *url_copy = malloc(length + 1);
    char *ca_copy = ca_length > 0 ? malloc(ca_length + 1) : NULL;
    if (url_copy == NULL || (ca_length > 0 && ca_copy == NULL)) {
        free(url_copy); free(ca_copy);
        fail.code = -2;
        return fail;
    }
    memcpy(url_copy, url, length); url_copy[length] = 0;
    if (ca_copy != NULL) { memcpy(ca_copy, ca_file, ca_length); ca_copy[ca_length] = 0; }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        free(url_copy); free(ca_copy); fail.code = -3; return fail;
    }
    Client *client = calloc(1, sizeof(*client));
    if (client == NULL) {
        free(url_copy); free(ca_copy); curl_global_cleanup(); fail.code = -2; return fail;
    }
    int code = uv_loop_init(&client->loop);
    if (code < 0) { free(client); free(url_copy); free(ca_copy); curl_global_cleanup(); fail.code = code; return fail; }
    client->url = url_copy;
    client->ca_file = ca_copy;
    code = uv_timer_init(&client->loop, &client->timer);
    if (code < 0) {
        zstd_http_close(client); fail.code = code; return fail;
    }
    client->timer.data = client;
    client->multi = curl_multi_init();
    client->easy = curl_easy_init();
    if (client->multi == NULL || client->easy == NULL) {
        zstd_http_close(client); fail.code = -2; return fail;
    }
    curl_multi_setopt(client->multi, CURLMOPT_SOCKETFUNCTION, set_socket);
    curl_multi_setopt(client->multi, CURLMOPT_SOCKETDATA, client);
    curl_multi_setopt(client->multi, CURLMOPT_TIMERFUNCTION, set_timeout);
    curl_multi_setopt(client->multi, CURLMOPT_TIMERDATA, client);
    CURLcode option = CURLE_OK;
#define SETOPT(key, value) do { if (option == CURLE_OK) option = curl_easy_setopt(client->easy, key, value); } while (0)
    SETOPT(CURLOPT_URL, url_copy);
    SETOPT(CURLOPT_PROTOCOLS_STR, "https");
    SETOPT(CURLOPT_REDIR_PROTOCOLS_STR, "https");
    SETOPT(CURLOPT_FOLLOWLOCATION, 0L);
    SETOPT(CURLOPT_PROXY, "");
    SETOPT(CURLOPT_SSL_VERIFYPEER, 1L);
    SETOPT(CURLOPT_SSL_VERIFYHOST, 2L);
    SETOPT(CURLOPT_TIMEOUT_MS, (long)timeout_ms);
    SETOPT(CURLOPT_HTTP_VERSION, force_http1 ? CURL_HTTP_VERSION_1_1 : CURL_HTTP_VERSION_2TLS);
    SETOPT(CURLOPT_HEADERFUNCTION, on_header);
    SETOPT(CURLOPT_HEADERDATA, client);
    SETOPT(CURLOPT_WRITEFUNCTION, on_body);
    SETOPT(CURLOPT_WRITEDATA, client);
    if (ca_copy != NULL) SETOPT(CURLOPT_CAINFO, ca_copy);
    const char *methods[] = {"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"};
    if (method == 1) SETOPT(CURLOPT_NOBODY, 1L);
    if (method != 0 && method != 1) SETOPT(CURLOPT_CUSTOMREQUEST, methods[method]);
    if (method >= 2 && method <= 4) {
        client->upload_enabled = 1;
        SETOPT(CURLOPT_UPLOAD, 1L);
        SETOPT(CURLOPT_READFUNCTION, on_upload);
        SETOPT(CURLOPT_READDATA, client);
    }
#undef SETOPT
    if (option != CURLE_OK) {
        zstd_http_close(client); fail.code = (int)option; return fail;
    }
    return (HttpOpen){client, 0, 0, 0};
}

static int start_transfer(Client *client) {
    if (client->started) return 0;
    if (client->headers != NULL) {
        CURLcode option = curl_easy_setopt(client->easy, CURLOPT_HTTPHEADER, client->headers);
        if (option != CURLE_OK) return (int)option;
    }
    CURLMcode added = curl_multi_add_handle(client->multi, client->easy);
    if (added != CURLM_OK) {
        return HTTP_MULTI_ERROR_BASE - (int)added;
    }
    client->started = 1;
    int running;
    added = curl_multi_socket_action(client->multi, CURL_SOCKET_TIMEOUT, 0, &running);
    if (added != CURLM_OK) client->failure = HTTP_MULTI_ERROR_BASE - (int)added;
    finished(client);
    return client->failure;
}

int32_t zstd_http_header(void *handle, const uint8_t *bytes, uintptr_t length) {
    Client *client = handle;
    if (client == NULL || client->started || bytes == NULL || length < HTTP_MIN_HEADER_LENGTH || length > HTTP_HEADER_MAX)
        return HTTP_INVALID_INPUT;
    size_t colon = 0;
    while (colon < length && bytes[colon] != ':') {
        unsigned char byte = bytes[colon];
        if (!((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
              (byte >= '0' && byte <= '9') || byte == '-')) return HTTP_INVALID_INPUT;
        colon++;
    }
    if (colon == 0 || colon >= length - 1 || bytes[colon + 1] != ' ') return HTTP_INVALID_INPUT;
    for (size_t i = colon + 2; i < length; i++)
        if (bytes[i] == '\r' || bytes[i] == '\n' || bytes[i] == 0) return HTTP_INVALID_INPUT;
    char *line = malloc(length + 1);
    if (line == NULL) return -2;
    memcpy(line, bytes, length); line[length] = 0;
    struct curl_slist *updated = curl_slist_append(client->headers, line);
    free(line);
    if (updated == NULL) return -2;
    client->headers = updated;
    return 0;
}

int32_t zstd_http_redirects(void *handle, int32_t maximum) {
    Client *client = handle;
    if (client == NULL || client->started || maximum < 0 || maximum > HTTP_MAX_REDIRECTS) return HTTP_INVALID_INPUT;
    CURLcode code = curl_easy_setopt(client->easy, CURLOPT_MAXREDIRS, (long)maximum);
    if (code != CURLE_OK) return (int)code;
    code = curl_easy_setopt(client->easy, CURLOPT_FOLLOWLOCATION,
                            maximum > 0 ? 1L : 0L);
    if (code == CURLE_OK) client->redirects_enabled = maximum > 0;
    return (int)code;
}

int32_t zstd_http_decompress(void *handle, int32_t enabled) {
    Client *client = handle;
    if (client == NULL || client->started || (enabled != 0 && enabled != 1)) return HTTP_INVALID_INPUT;
    return (int)curl_easy_setopt(client->easy, CURLOPT_ACCEPT_ENCODING,
                                 enabled ? "" : NULL);
}

HttpOpen zstd_http_cookie_open(void) {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return (HttpOpen){NULL, -3, 0, 0};
    CURLSH *share = curl_share_init();
    if (share == NULL) {
        curl_global_cleanup();
        return (HttpOpen){NULL, -2, 0, 0};
    }
    CURLSHcode code = curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE);
    if (code != CURLSHE_OK) {
        curl_share_cleanup(share);
        curl_global_cleanup();
        return (HttpOpen){NULL, HTTP_SHARE_ERROR_BASE - (int)code, 0, 0};
    }
    return (HttpOpen){share, 0, 0, 0};
}

int32_t zstd_http_cookie_close(void *handle) {
    if (handle == NULL) return HTTP_INVALID_INPUT;
    CURLSHcode code = curl_share_cleanup((CURLSH *)handle);
    if (code == CURLSHE_OK) curl_global_cleanup();
    return code == CURLSHE_OK ? 0 : HTTP_SHARE_ERROR_BASE - (int)code;
}

int32_t zstd_http_cookie_attach(void *handle, void *jar) {
    Client *client = handle;
    if (client == NULL || client->started || jar == NULL) return HTTP_INVALID_INPUT;
    CURLcode code = curl_easy_setopt(client->easy, CURLOPT_SHARE, (CURLSH *)jar);
    if (code != CURLE_OK) return (int)code;
    code = curl_easy_setopt(client->easy, CURLOPT_COOKIEFILE, "");
    return (int)code;
}

int32_t zstd_http_proxy_explicit(void *handle, const uint8_t *bytes, uintptr_t length) {
    Client *client = handle;
    if (client == NULL || client->started || bytes == NULL || length == 0 ||
        length > HTTP_TEXT_MAX || memchr(bytes, 0, length) != NULL) return HTTP_INVALID_INPUT;
    char *copy = malloc(length + 1);
    if (copy == NULL) return -2;
    memcpy(copy, bytes, length); copy[length] = 0;
    CURLcode code = curl_easy_setopt(client->easy, CURLOPT_NOPROXY, "");
    if (code == CURLE_OK) code = curl_easy_setopt(client->easy, CURLOPT_PROXY, copy);
    if (code != CURLE_OK) { free(copy); return (int)code; }
    free(client->proxy);
    client->proxy = copy;
    return 0;
}

int32_t zstd_http_proxy_system(void *handle) {
    Client *client = handle;
    if (client == NULL || client->started) return HTTP_INVALID_INPUT;
    CURLcode code = curl_easy_setopt(client->easy, CURLOPT_PROXY, NULL);
    if (code == CURLE_OK) code = curl_easy_setopt(client->easy, CURLOPT_NOPROXY, NULL);
    if (code != CURLE_OK) return (int)code;
    free(client->proxy);
    client->proxy = NULL;
    return 0;
}

int32_t zstd_http_identity_pkcs12(void *handle, const uint8_t *path,
                                  uintptr_t path_length, const uint8_t *password,
                                  uintptr_t password_length) {
#ifdef _WIN32
    (void)handle; (void)path; (void)path_length;
    (void)password; (void)password_length;
    return -5;
#else
    Client *client = handle;
    if (client == NULL || client->started || path == NULL || path_length == 0 ||
        path_length > HTTP_TEXT_MAX || password_length > HTTP_TEXT_MAX ||
        memchr(path, 0, path_length) != NULL ||
        (password_length > 0 && (password == NULL ||
         memchr(password, 0, password_length) != NULL))) return HTTP_INVALID_INPUT;
    char *path_copy = malloc(path_length + 1);
    char *password_copy = malloc(password_length + 1);
    if (path_copy == NULL || password_copy == NULL) {
        free(path_copy); free(password_copy); return -2;
    }
    memcpy(path_copy, path, path_length); path_copy[path_length] = 0;
    if (password_length > 0) memcpy(password_copy, password, password_length);
    password_copy[password_length] = 0;
    CURLcode code = curl_easy_setopt(client->easy, CURLOPT_SSLCERTTYPE, "P12");
    if (code == CURLE_OK) code = curl_easy_setopt(client->easy, CURLOPT_SSLCERT, path_copy);
    if (code == CURLE_OK) code = curl_easy_setopt(client->easy, CURLOPT_KEYPASSWD, password_copy);
    if (code != CURLE_OK) {
        volatile char *secret = password_copy;
        for (size_t i = 0; i < password_length; i++) secret[i] = 0;
        free(path_copy); free(password_copy); return (int)code;
    }
    free(client->identity_path);
    if (client->identity_password != NULL) {
        volatile char *secret = client->identity_password;
        for (size_t i = 0; i < client->identity_password_length; i++) secret[i] = 0;
        free(client->identity_password);
    }
    client->identity_path = path_copy;
    client->identity_password = password_copy;
    client->identity_password_length = password_length;
    return 0;
#endif
}

int32_t zstd_http_identity_store(void *handle, const uint8_t *selector,
                                 uintptr_t length) {
#ifndef _WIN32
    (void)handle; (void)selector; (void)length;
    return -5;
#else
    Client *client = handle;
    if (client == NULL || client->started || selector == NULL || length == 0 ||
        length > HTTP_TEXT_MAX || memchr(selector, 0, length) != NULL) return HTTP_INVALID_INPUT;
    char *copy = malloc(length + 1);
    if (copy == NULL) return -2;
    memcpy(copy, selector, length); copy[length] = 0;
    CURLcode code = curl_easy_setopt(client->easy, CURLOPT_SSLCERT, copy);
    if (code != CURLE_OK) { free(copy); return (int)code; }
    free(client->identity_path);
    client->identity_path = copy;
    return 0;
#endif
}

HttpRead zstd_http_upload(void *handle, const uint8_t *bytes, uintptr_t length) {
    Client *client = handle;
    if (client == NULL || !client->upload_enabled || client->upload_eof ||
        bytes == NULL || length == 0) return (HttpRead){0, HTTP_INVALID_INPUT, 0};
    int code = start_transfer(client);
    if (code != 0) return (HttpRead){0, code, 0};
    while (client->upload_offset != client->upload_used && !client->done && client->failure == 0)
        uv_run(&client->loop, UV_RUN_ONCE);
    if (client->failure != 0) return (HttpRead){0, client->failure, 0};
    if (client->result != 0) return (HttpRead){0, client->result, 0};
    if (client->done) return (HttpRead){0, -4, 0};
    client->upload_offset = client->upload_used = 0;
    size_t count = length < sizeof(client->upload) ? length : sizeof(client->upload);
    memcpy(client->upload, bytes, count);
    client->upload_used = count;
    if (client->upload_paused) {
        client->upload_paused = 0;
        CURLcode resumed = curl_easy_pause(client->easy, CURLPAUSE_CONT);
        if (resumed != CURLE_OK) return (HttpRead){0, (int)resumed, 0};
        finished(client);
    }
    return (HttpRead){count, 0, 0};
}

HttpOpen zstd_http_finish(void *handle) {
    Client *client = handle;
    HttpOpen fail = {NULL, HTTP_INVALID_INPUT, 0, 0};
    if (client == NULL) return fail;
    client->upload_eof = 1;
    int code = start_transfer(client);
    if (code != 0) client->failure = code;
    if (client->upload_paused && client->failure == 0) {
        client->upload_paused = 0;
        CURLcode resumed = curl_easy_pause(client->easy, CURLPAUSE_CONT);
        if (resumed != CURLE_OK) client->failure = (int)resumed;
        finished(client);
    }
    while (!client->headers_ready && !client->done && client->failure == 0)
        uv_run(&client->loop, UV_RUN_ONCE);
    if (client->failure != 0 || client->result != 0) {
        fail.code = client->failure != 0 ? client->failure : client->result;
        return fail;
    }
    curl_easy_getinfo(client->easy, CURLINFO_RESPONSE_CODE, &client->status);
    curl_easy_getinfo(client->easy, CURLINFO_HTTP_VERSION, &client->version);
    return (HttpOpen){client, 0, (int32_t)client->status, (int32_t)client->version};
}

HttpOpen zstd_http_get(const uint8_t *url, uintptr_t length, int32_t timeout_ms,
                      const uint8_t *ca_file, uintptr_t ca_length, int32_t force_http1) {
    HttpOpen opened = zstd_http_begin(url, length, timeout_ms,
                                     ca_file, ca_length, force_http1, 0);
    if (opened.code != 0) return opened;
    HttpOpen finished_request = zstd_http_finish(opened.handle);
    if (finished_request.code != 0) zstd_http_close(opened.handle);
    return finished_request;
}

HttpRead zstd_http_read(void *handle, uint8_t *target, uintptr_t capacity) {
    Client *client = handle;
    if (client == NULL || target == NULL || capacity == 0)
        return (HttpRead){0, HTTP_INVALID_INPUT, 0};
    while (client->offset == client->used && !client->done && client->failure == 0) {
        client->offset = client->used = 0;
        if (client->paused) {
            client->paused = 0;
            CURLcode code = curl_easy_pause(client->easy, CURLPAUSE_CONT);
            if (code != CURLE_OK) return (HttpRead){0, (int)code, 0};
            finished(client);
        }
        if (!client->done && client->used == 0 && client->failure == 0)
            uv_run(&client->loop, UV_RUN_ONCE);
    }
    size_t available = client->used - client->offset;
    if (available > capacity) available = capacity;
    if (available > 0) {
        memcpy(target, client->body + client->offset, available);
        client->offset += available;
        return (HttpRead){available, 0, 0};
    }
    if (client->failure != 0) return (HttpRead){0, client->failure, 0};
    if (client->result != 0) return (HttpRead){0, client->result, 0};
    return (HttpRead){0, 0, 1};
}
