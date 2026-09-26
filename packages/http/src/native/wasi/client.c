#include "command.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { void *handle; int32_t code; int32_t status; int32_t version; } HttpOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } HttpRead;

enum { INVALID_INPUT = -1, NO_MEMORY = -2, UNSUPPORTED = -5, CANCELLED = -6, WASI_ERROR = -100 };

typedef struct {
    command_waitable_set_t waits;
    wasi_http_types_stream_u8_t body;
    wasi_http_types_future_result_option_own_trailers_error_code_t trailers;
    wasi_http_types_future_result_void_error_code_writer_t completion;
    int body_open;
    int trailers_open;
    int completion_open;
} Client;

static int wait_for(command_waitable_set_t set, uint32_t handle, command_event_code_t expected,
                    uint32_t *status) {
    command_waitable_join(handle, set);
    command_event_t event;
    command_waitable_set_wait(set, &event);
    command_waitable_join(handle, 0);
    *status = event.code;
    return event.event == expected && event.waitable == handle ? 0 : CANCELLED;
}

static int finish_future_write(command_waitable_set_t set, uint32_t writer,
                               command_waitable_status_t status) {
    if (status == COMMAND_WAITABLE_STATUS_BLOCKED) {
        uint32_t completed;
        int code = wait_for(set, writer, COMMAND_EVENT_FUTURE_WRITE, &completed);
        if (code != 0) return code;
        status = completed;
    }
    return COMMAND_WAITABLE_STATE(status) == COMMAND_WAITABLE_COMPLETED ? 0 : CANCELLED;
}

static int https_url(const uint8_t *url, uintptr_t length,
                     command_string_t *authority, command_string_t *path,
                     uint8_t **owned_path) {
    *owned_path = NULL;
    if (url == NULL || length < 9 || memcmp(url, "https://", 8) != 0 ||
        memchr(url, 0, length) != NULL) return INVALID_INPUT;
    size_t end = 8;
    while (end < length && url[end] != '/' && url[end] != '?' && url[end] != '#') end++;
    if (end == 8 || (end < length && url[end] == '#')) return INVALID_INPUT;
    for (size_t i = 8; i < end; i++) if (url[i] == '@') return INVALID_INPUT;
    authority->ptr = (uint8_t *)url + 8;
    authority->len = end - 8;
    static uint8_t slash[] = "/";
    path->ptr = end == length ? slash : (uint8_t *)url + end;
    path->len = end == length ? 1 : length - end;
    if (memchr(path->ptr, '#', path->len) != NULL) return INVALID_INPUT;
    if (path->ptr[0] == '?') {
        *owned_path = malloc(path->len + 1);
        if (*owned_path == NULL) return NO_MEMORY;
        (*owned_path)[0] = '/';
        memcpy(*owned_path + 1, path->ptr, path->len);
        path->ptr = *owned_path;
        path->len++;
    }
    return 0;
}

static int close_client(Client *client) {
    if (client == NULL) return 0;
    if (client->body_open) {
        wasi_http_types_stream_u8_drop_readable(client->body);
    }
    if (client->trailers_open)
        wasi_http_types_future_result_option_own_trailers_error_code_drop_readable(client->trailers);
    int code = 0;
    if (client->completion_open) {
        wasi_http_types_result_void_error_code_t incomplete = {0};
        incomplete.is_err = true;
        incomplete.val.err.tag = WASI_HTTP_TYPES_ERROR_CODE_HTTP_RESPONSE_INCOMPLETE;
        command_waitable_status_t status =
            wasi_http_types_future_result_void_error_code_write(client->completion, &incomplete);
        code = finish_future_write(client->waits, client->completion, status);
        wasi_http_types_future_result_void_error_code_drop_writable(client->completion);
    }
    command_waitable_set_drop(client->waits);
    free(client);
    return code;
}

int32_t zstd_http_close(void *handle) {
    return close_client(handle);
}

int32_t zstd_http_cookie_close(void *handle) {
    (void)handle;
    return UNSUPPORTED;
}

HttpOpen zstd_http_begin(const uint8_t *url, uintptr_t length, int32_t timeout_ms,
                        const uint8_t *ca_file, uintptr_t ca_length,
                        int32_t force_http1, int32_t method) {
    (void)url; (void)length; (void)timeout_ms; (void)ca_file;
    (void)ca_length; (void)force_http1; (void)method;
    return (HttpOpen){NULL, UNSUPPORTED, 0, 0};
}

int32_t zstd_http_header(void *handle, const uint8_t *bytes, uintptr_t length) {
    (void)handle; (void)bytes; (void)length;
    return UNSUPPORTED;
}

int32_t zstd_http_redirects(void *handle, int32_t maximum) {
    (void)handle; (void)maximum;
    return UNSUPPORTED;
}

int32_t zstd_http_decompress(void *handle, int32_t enabled) {
    (void)handle; (void)enabled;
    return UNSUPPORTED;
}

HttpOpen zstd_http_cookie_open(void) { return (HttpOpen){NULL, UNSUPPORTED, 0, 0}; }

int32_t zstd_http_cookie_attach(void *handle, void *jar) {
    (void)handle; (void)jar;
    return UNSUPPORTED;
}

int32_t zstd_http_proxy_explicit(void *handle, const uint8_t *bytes, uintptr_t length) {
    (void)handle; (void)bytes; (void)length;
    return UNSUPPORTED;
}

int32_t zstd_http_proxy_system(void *handle) {
    (void)handle;
    return UNSUPPORTED;
}

int32_t zstd_http_identity_pkcs12(void *handle, const uint8_t *path,
                                  uintptr_t path_length, const uint8_t *password,
                                  uintptr_t password_length) {
    (void)handle; (void)path; (void)path_length;
    (void)password; (void)password_length;
    return UNSUPPORTED;
}

int32_t zstd_http_identity_store(void *handle, const uint8_t *selector,
                                 uintptr_t length) {
    (void)handle; (void)selector; (void)length;
    return UNSUPPORTED;
}

HttpRead zstd_http_upload(void *handle, const uint8_t *bytes, uintptr_t length) {
    (void)handle; (void)bytes; (void)length;
    return (HttpRead){0, UNSUPPORTED, 0};
}

HttpOpen zstd_http_finish(void *handle) {
    (void)handle;
    return (HttpOpen){NULL, UNSUPPORTED, 0, 0};
}

HttpOpen zstd_http_get(const uint8_t *url, uintptr_t length, int32_t timeout_ms,
                      const uint8_t *ca_file, uintptr_t ca_length, int32_t force_http1) {
    (void)ca_file;
    if (ca_length != 0 || force_http1) return (HttpOpen){NULL, UNSUPPORTED, 0, 0};
    if (timeout_ms <= 0)
        return (HttpOpen){NULL, INVALID_INPUT, 0, 0};
    command_string_t authority, path;
    uint8_t *owned_path;
    int code = https_url(url, length, &authority, &path, &owned_path);
    if (code != 0) return (HttpOpen){NULL, code, 0, 0};

    command_waitable_set_t waits = command_waitable_set_new();
    wasi_http_types_own_request_options_t options =
        wasi_http_types_constructor_request_options();
    wasi_http_types_borrow_request_options_t borrowed_options =
        wasi_http_types_borrow_request_options(options);
    wasi_http_types_duration_t duration = (uint64_t)timeout_ms * 1000000;
    wasi_http_types_request_options_error_t option_error;
    if (!wasi_http_types_method_request_options_set_connect_timeout(borrowed_options, &duration, &option_error) ||
        !wasi_http_types_method_request_options_set_first_byte_timeout(borrowed_options, &duration, &option_error) ||
        !wasi_http_types_method_request_options_set_between_bytes_timeout(borrowed_options, &duration, &option_error)) {
        wasi_http_types_request_options_drop_own(options);
        command_waitable_set_drop(waits);
        free(owned_path);
        return (HttpOpen){NULL, UNSUPPORTED, 0, 0};
    }
    wasi_http_types_future_result_option_own_trailers_error_code_writer_t writer;
    wasi_http_types_future_result_option_own_trailers_error_code_t trailers =
        wasi_http_types_future_result_option_own_trailers_error_code_new(&writer);
    wasi_http_types_tuple2_own_request_future_result_void_error_code_t request;
    wasi_http_types_static_request_new(wasi_http_types_constructor_fields(), NULL, trailers, &options, &request);
    wasi_http_types_borrow_request_t borrowed = wasi_http_types_borrow_request(request.f0);
    wasi_http_types_scheme_t scheme = {.tag = WASI_HTTP_TYPES_SCHEME_HTTPS};
    int valid = wasi_http_types_method_request_set_scheme(borrowed, &scheme) &&
        wasi_http_types_method_request_set_authority(borrowed, &authority) &&
        wasi_http_types_method_request_set_path_with_query(borrowed, &path);
    free(owned_path);
    if (!valid) {
        wasi_http_types_request_drop_own(request.f0);
        wasi_http_types_future_result_void_error_code_drop_readable(request.f1);
        wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(writer);
        command_waitable_set_drop(waits);
        return (HttpOpen){NULL, INVALID_INPUT, 0, 0};
    }

    wasi_http_client_result_own_response_error_code_t result = {0};
    command_subtask_status_t sent = wasi_http_client_send(request.f0, &result);
    wasi_http_types_result_option_own_trailers_error_code_t empty = {0};
    command_waitable_status_t written =
        wasi_http_types_future_result_option_own_trailers_error_code_write(writer, &empty);
    code = finish_future_write(waits, writer, written);
    wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(writer);
    if (COMMAND_SUBTASK_STATE(sent) == COMMAND_SUBTASK_STARTED) {
        command_subtask_t task = COMMAND_SUBTASK_HANDLE(sent);
        uint32_t completed;
        if (code == 0) code = wait_for(waits, task, COMMAND_EVENT_SUBTASK, &completed);
        if (code == 0 && completed != COMMAND_SUBTASK_RETURNED) code = CANCELLED;
        command_subtask_drop(task);
    } else if (COMMAND_SUBTASK_STATE(sent) != COMMAND_SUBTASK_RETURNED) {
        code = CANCELLED;
    }
    wasi_http_types_future_result_void_error_code_drop_readable(request.f1);
    if (code != 0) {
        command_waitable_set_drop(waits);
        return (HttpOpen){NULL, code, 0, 0};
    }
    if (result.is_err) {
        int error = WASI_ERROR - result.val.err.tag;
        wasi_http_client_result_own_response_error_code_free(&result);
        command_waitable_set_drop(waits);
        return (HttpOpen){NULL, error, 0, 0};
    }

    Client *client = calloc(1, sizeof(*client));
    if (client == NULL) {
        wasi_http_client_result_own_response_error_code_free(&result);
        command_waitable_set_drop(waits);
        return (HttpOpen){NULL, NO_MEMORY, 0, 0};
    }
    wasi_http_types_borrow_response_t borrowed_response =
        wasi_http_types_borrow_response(result.val.ok);
    uint16_t status = wasi_http_types_method_response_get_status_code(borrowed_response);
    wasi_http_types_future_result_void_error_code_writer_t completion;
    wasi_http_types_future_result_void_error_code_t completed =
        wasi_http_types_future_result_void_error_code_new(&completion);
    wasi_http_types_tuple2_stream_u8_future_result_option_own_trailers_error_code_t body;
    wasi_http_types_static_response_consume_body(result.val.ok, completed, &body);
    *client = (Client){waits, body.f0, body.f1, completion, 1, 1, 1};
    return (HttpOpen){client, 0, status, 0};
}

HttpRead zstd_http_read(void *handle, uint8_t *target, uintptr_t capacity) {
    Client *client = handle;
    if (client == NULL || target == NULL || capacity == 0) return (HttpRead){0, INVALID_INPUT, 0};
    if (!client->body_open) return (HttpRead){0, 0, 1};
    for (;;) {
        command_waitable_status_t status =
            wasi_http_types_stream_u8_read(client->body, target, capacity);
        if (status == COMMAND_WAITABLE_STATUS_BLOCKED) {
            uint32_t completed;
            int code = wait_for(client->waits, client->body, COMMAND_EVENT_STREAM_READ, &completed);
            if (code != 0) return (HttpRead){0, code, 0};
            status = completed;
        }
        if (COMMAND_WAITABLE_STATE(status) == COMMAND_WAITABLE_COMPLETED)
            return (HttpRead){COMMAND_WAITABLE_COUNT(status), 0, 0};
        if (COMMAND_WAITABLE_STATE(status) != COMMAND_WAITABLE_DROPPED)
            return (HttpRead){0, CANCELLED, 0};
        wasi_http_types_stream_u8_drop_readable(client->body);
        client->body_open = 0;
        wasi_http_types_result_option_own_trailers_error_code_t trailers_result;
        for (;;) {
            status = wasi_http_types_future_result_option_own_trailers_error_code_read(
                client->trailers, &trailers_result);
            if (status != COMMAND_WAITABLE_STATUS_BLOCKED) break;
            uint32_t completed;
            int code = wait_for(client->waits, client->trailers, COMMAND_EVENT_FUTURE_READ, &completed);
            if (code != 0) return (HttpRead){0, code, 0};
            status = completed;
            break;
        }
        wasi_http_types_future_result_option_own_trailers_error_code_drop_readable(client->trailers);
        client->trailers_open = 0;
        int code = COMMAND_WAITABLE_STATE(status) == COMMAND_WAITABLE_COMPLETED &&
                   !trailers_result.is_err ? 0 : WASI_ERROR;
        if (COMMAND_WAITABLE_STATE(status) == COMMAND_WAITABLE_COMPLETED) {
            if (!trailers_result.is_err && trailers_result.val.ok.is_some)
                wasi_http_types_fields_drop_own(trailers_result.val.ok.val);
            wasi_http_types_result_option_own_trailers_error_code_free(&trailers_result);
        }
        if (code == 0) {
            wasi_http_types_result_void_error_code_t completed = {0};
            status = wasi_http_types_future_result_void_error_code_write(client->completion, &completed);
            code = finish_future_write(client->waits, client->completion, status);
        }
        wasi_http_types_future_result_void_error_code_drop_writable(client->completion);
        client->completion_open = 0;
        return (HttpRead){0, code, code == 0};
    }
}
