#include "command.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { void *handle; int32_t code; int32_t status; int32_t version; } HttpOpen;
typedef struct { uintptr_t count; int32_t code; int32_t eof; } HttpRead;

enum { INVALID_INPUT = -1, NO_MEMORY = -2, UNSUPPORTED = -5, CANCELLED = -6, WASI_ERROR = -100 };

typedef struct {
    int kind;
    command_waitable_set_t waits;
    wasi_http_types_stream_u8_t body;
    wasi_http_types_future_result_option_own_trailers_error_code_t trailers;
    wasi_http_types_future_result_void_error_code_writer_t completion;
    wasi_http_types_future_result_void_error_code_t request_completion;
    int body_open;
    int trailers_open;
    int completion_open;
    int request_completion_open;
} Client;

typedef struct {
    int kind;
    command_waitable_set_t waits;
    uint8_t *url;
    size_t url_length;
    int32_t timeout_ms;
    int32_t method;
    wasi_http_types_own_fields_t headers;
    int headers_open;
    wasi_http_types_stream_u8_writer_t upload;
    int upload_open;
    wasi_http_types_future_result_option_own_trailers_error_code_writer_t trailers;
    int trailers_open;
    wasi_http_types_future_result_void_error_code_t completion;
    int completion_open;
    command_subtask_t task;
    int task_open;
    wasi_http_client_result_own_response_error_code_t result;
    int sent;
    int result_ready;
} Request;

enum { RESPONSE_KIND = 1, REQUEST_KIND = 2 };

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

static int http_url(const uint8_t *url, uintptr_t length,
                    command_string_t *authority, command_string_t *path,
                    wasi_http_types_scheme_t *scheme, uint8_t **owned_path) {
    *owned_path = NULL;
    if (url == NULL || length < 8 || memchr(url, 0, length) != NULL)
        return INVALID_INPUT;
    size_t prefix;
    if (memcmp(url, "https://", 8) == 0) {
        prefix = 8;
        scheme->tag = WASI_HTTP_TYPES_SCHEME_HTTPS;
    } else if (memcmp(url, "http://", 7) == 0) {
        prefix = 7;
        scheme->tag = WASI_HTTP_TYPES_SCHEME_HTTP;
    } else return INVALID_INPUT;
    size_t end = prefix;
    while (end < length && url[end] != '/' && url[end] != '?' && url[end] != '#') end++;
    if (end == prefix || (end < length && url[end] == '#')) return INVALID_INPUT;
    for (size_t i = prefix; i < end; i++) if (url[i] == '@') return INVALID_INPUT;
    authority->ptr = (uint8_t *)url + prefix;
    authority->len = end - prefix;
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
    if (client->request_completion_open)
        wasi_http_types_future_result_void_error_code_drop_readable(client->request_completion);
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
    if (handle != NULL && *(int *)handle == REQUEST_KIND) {
        Request *request = handle;
        if (request->headers_open) wasi_http_types_fields_drop_own(request->headers);
        if (request->upload_open) wasi_http_types_stream_u8_drop_writable(request->upload);
        if (request->trailers_open) {
            wasi_http_types_result_option_own_trailers_error_code_t failed = {0};
            failed.is_err = true;
            failed.val.err.tag = WASI_HTTP_TYPES_ERROR_CODE_HTTP_REQUEST_BODY_SIZE;
            command_waitable_status_t status =
                wasi_http_types_future_result_option_own_trailers_error_code_write(request->trailers, &failed);
            (void)finish_future_write(request->waits, request->trailers, status);
            wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(request->trailers);
        }
        if (request->task_open) {
            command_subtask_status_t status = command_subtask_cancel(request->task);
            if (COMMAND_SUBTASK_STATE(status) == COMMAND_SUBTASK_STARTED_CANCELLED) {
                uint32_t completed;
                (void)wait_for(request->waits, request->task, COMMAND_EVENT_SUBTASK, &completed);
                if (completed == COMMAND_SUBTASK_RETURNED) request->result_ready = 1;
            }
            if (COMMAND_SUBTASK_STATE(status) == COMMAND_SUBTASK_RETURNED)
                request->result_ready = 1;
            command_subtask_drop(request->task);
        }
        if (request->result_ready)
            wasi_http_client_result_own_response_error_code_free(&request->result);
        if (request->completion_open)
            wasi_http_types_future_result_void_error_code_drop_readable(request->completion);
        command_waitable_set_drop(request->waits);
        free(request->url);
        free(request);
        return 0;
    }
    return close_client(handle);
}

int32_t zstd_http_cookie_close(void *handle) {
    (void)handle;
    return UNSUPPORTED;
}

static HttpOpen open_response(command_waitable_set_t waits,
                              wasi_http_types_own_response_t response) {
    Client *client = calloc(1, sizeof(*client));
    if (client == NULL) {
        wasi_http_types_response_drop_own(response);
        command_waitable_set_drop(waits);
        return (HttpOpen){NULL, NO_MEMORY, 0, 0};
    }
    uint16_t status = wasi_http_types_method_response_get_status_code(
        wasi_http_types_borrow_response(response));
    wasi_http_types_future_result_void_error_code_writer_t completion;
    wasi_http_types_future_result_void_error_code_t completed =
        wasi_http_types_future_result_void_error_code_new(&completion);
    wasi_http_types_tuple2_stream_u8_future_result_option_own_trailers_error_code_t body;
    wasi_http_types_static_response_consume_body(response, completed, &body);
    *client = (Client){.kind = RESPONSE_KIND, .waits = waits, .body = body.f0,
                       .trailers = body.f1, .completion = completion,
                       .body_open = 1, .trailers_open = 1, .completion_open = 1};
    return (HttpOpen){client, 0, status, 0};
}

static int request_start(Request *request) {
    if (request->sent) return 0;
    command_string_t authority, path;
    uint8_t *owned_path;
    wasi_http_types_scheme_t scheme = {0};
    int code = http_url(request->url, request->url_length,
                        &authority, &path, &scheme, &owned_path);
    if (code != 0) return code;
    wasi_http_types_own_request_options_t options =
        wasi_http_types_constructor_request_options();
    wasi_http_types_borrow_request_options_t borrowed_options =
        wasi_http_types_borrow_request_options(options);
    wasi_http_types_duration_t duration = (uint64_t)request->timeout_ms * 1000000;
    wasi_http_types_request_options_error_t option_error;
    if (!wasi_http_types_method_request_options_set_connect_timeout(borrowed_options, &duration, &option_error) ||
        !wasi_http_types_method_request_options_set_first_byte_timeout(borrowed_options, &duration, &option_error) ||
        !wasi_http_types_method_request_options_set_between_bytes_timeout(borrowed_options, &duration, &option_error)) {
        wasi_http_types_request_options_drop_own(options);
        free(owned_path);
        return UNSUPPORTED;
    }
    wasi_http_types_stream_u8_t body = wasi_http_types_stream_u8_new(&request->upload);
    request->upload_open = 1;
    wasi_http_types_future_result_option_own_trailers_error_code_t trailers =
        wasi_http_types_future_result_option_own_trailers_error_code_new(&request->trailers);
    request->trailers_open = 1;
    wasi_http_types_tuple2_own_request_future_result_void_error_code_t outgoing;
    wasi_http_types_static_request_new(request->headers, &body, trailers, &options, &outgoing);
    request->headers_open = 0;
    request->completion = outgoing.f1;
    request->completion_open = 1;
    wasi_http_types_borrow_request_t borrowed = wasi_http_types_borrow_request(outgoing.f0);
    static const uint8_t methods[] = {
        WASI_HTTP_TYPES_METHOD_GET, WASI_HTTP_TYPES_METHOD_HEAD,
        WASI_HTTP_TYPES_METHOD_POST, WASI_HTTP_TYPES_METHOD_PUT,
        WASI_HTTP_TYPES_METHOD_PATCH, WASI_HTTP_TYPES_METHOD_DELETE,
        WASI_HTTP_TYPES_METHOD_OPTIONS
    };
    wasi_http_types_method_t method = {.tag = methods[request->method]};
    int valid = wasi_http_types_method_request_set_scheme(borrowed, &scheme) &&
        wasi_http_types_method_request_set_authority(borrowed, &authority) &&
        wasi_http_types_method_request_set_path_with_query(borrowed, &path) &&
        wasi_http_types_method_request_set_method(borrowed, &method);
    free(owned_path);
    if (!valid) {
        wasi_http_types_request_drop_own(outgoing.f0);
        wasi_http_types_stream_u8_drop_writable(request->upload);
        request->upload_open = 0;
        wasi_http_types_result_option_own_trailers_error_code_t failed = {0};
        failed.is_err = true;
        failed.val.err.tag = WASI_HTTP_TYPES_ERROR_CODE_HTTP_REQUEST_BODY_SIZE;
        command_waitable_status_t status =
            wasi_http_types_future_result_option_own_trailers_error_code_write(request->trailers, &failed);
        (void)finish_future_write(request->waits, request->trailers, status);
        wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(request->trailers);
        request->trailers_open = 0;
        return INVALID_INPUT;
    }
    command_subtask_status_t sent = wasi_http_client_send(outgoing.f0, &request->result);
    if (COMMAND_SUBTASK_STATE(sent) == COMMAND_SUBTASK_STARTED) {
        request->task = COMMAND_SUBTASK_HANDLE(sent);
        request->task_open = 1;
    } else if (COMMAND_SUBTASK_STATE(sent) == COMMAND_SUBTASK_RETURNED) {
        request->result_ready = 1;
    } else {
        return CANCELLED;
    }
    request->sent = 1;
    return 0;
}

HttpOpen zstd_http_begin(const uint8_t *url, uintptr_t length, int32_t timeout_ms,
                        const uint8_t *ca_file, uintptr_t ca_length,
                        int32_t force_http1, int32_t method) {
    (void)ca_file;
    if (ca_length != 0 || force_http1) return (HttpOpen){NULL, UNSUPPORTED, 0, 0};
    if (timeout_ms <= 0 || method < 0 || method > 6)
        return (HttpOpen){NULL, INVALID_INPUT, 0, 0};
    command_string_t authority, path;
    uint8_t *owned_path;
    wasi_http_types_scheme_t scheme = {0};
    int code = http_url(url, length, &authority, &path, &scheme, &owned_path);
    free(owned_path);
    if (code != 0) return (HttpOpen){NULL, code, 0, 0};
    Request *request = calloc(1, sizeof(*request));
    if (request == NULL) return (HttpOpen){NULL, NO_MEMORY, 0, 0};
    request->url = malloc(length);
    if (request->url == NULL) {
        free(request);
        return (HttpOpen){NULL, NO_MEMORY, 0, 0};
    }
    memcpy(request->url, url, length);
    request->kind = REQUEST_KIND;
    request->url_length = length;
    request->timeout_ms = timeout_ms;
    request->method = method;
    request->waits = command_waitable_set_new();
    request->headers = wasi_http_types_constructor_fields();
    request->headers_open = 1;
    return (HttpOpen){request, 0, 0, 0};
}

int32_t zstd_http_header(void *handle, const uint8_t *bytes, uintptr_t length) {
    Request *request = handle;
    if (request == NULL || request->kind != REQUEST_KIND || !request->headers_open ||
        bytes == NULL || length < 3) return INVALID_INPUT;
    const uint8_t *colon = memchr(bytes, ':', length);
    if (colon == NULL || colon == bytes || colon + 2 > bytes + length || colon[1] != ' ')
        return INVALID_INPUT;
    for (size_t i = 0; i < length; i++)
        if (bytes[i] == '\r' || bytes[i] == '\n') return INVALID_INPUT;
    wasi_http_types_field_name_t name = {(uint8_t *)bytes, (size_t)(colon - bytes)};
    wasi_http_types_field_value_t value = {(uint8_t *)colon + 2,
                                            length - (size_t)(colon - bytes) - 2};
    wasi_http_types_header_error_t error;
    return wasi_http_types_method_fields_append(
        wasi_http_types_borrow_fields(request->headers), &name, &value, &error)
        ? 0 : INVALID_INPUT;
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
    Request *request = handle;
    if (request == NULL || request->kind != REQUEST_KIND || bytes == NULL || length == 0)
        return (HttpRead){0, INVALID_INPUT, 0};
    int code = request_start(request);
    if (code != 0) return (HttpRead){0, code, 0};
    command_waitable_status_t status =
        wasi_http_types_stream_u8_write(request->upload, bytes, length);
    if (status == COMMAND_WAITABLE_STATUS_BLOCKED) {
        uint32_t completed;
        code = wait_for(request->waits, request->upload, COMMAND_EVENT_STREAM_WRITE, &completed);
        if (code != 0) return (HttpRead){0, code, 0};
        status = completed;
    }
    if (COMMAND_WAITABLE_STATE(status) != COMMAND_WAITABLE_COMPLETED)
        return (HttpRead){0, CANCELLED, 0};
    return (HttpRead){COMMAND_WAITABLE_COUNT(status), 0, 0};
}

HttpOpen zstd_http_finish(void *handle) {
    Request *request = handle;
    if (request == NULL || request->kind != REQUEST_KIND)
        return (HttpOpen){NULL, INVALID_INPUT, 0, 0};
    int code = request_start(request);
    if (code != 0) return (HttpOpen){NULL, code, 0, 0};
    wasi_http_types_stream_u8_drop_writable(request->upload);
    request->upload_open = 0;
    wasi_http_types_result_option_own_trailers_error_code_t empty = {0};
    command_waitable_status_t written =
        wasi_http_types_future_result_option_own_trailers_error_code_write(request->trailers, &empty);
    code = finish_future_write(request->waits, request->trailers, written);
    wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(request->trailers);
    request->trailers_open = 0;
    if (request->task_open) {
        uint32_t completed;
        if (code == 0) code = wait_for(request->waits, request->task, COMMAND_EVENT_SUBTASK, &completed);
        if (code == 0 && completed != COMMAND_SUBTASK_RETURNED) code = CANCELLED;
        if (code == 0) request->result_ready = 1;
        command_subtask_drop(request->task);
        request->task_open = 0;
    }
    if (code != 0) return (HttpOpen){NULL, code, 0, 0};
    if (request->result.is_err) {
        code = WASI_ERROR - request->result.val.err.tag;
        wasi_http_client_result_own_response_error_code_free(&request->result);
        request->result_ready = 0;
        return (HttpOpen){NULL, code, 0, 0};
    }
    HttpOpen response = open_response(request->waits, request->result.val.ok);
    if (response.code == 0) {
        Client *client = response.handle;
        client->request_completion = request->completion;
        client->request_completion_open = 1;
    } else {
        wasi_http_types_future_result_void_error_code_drop_readable(request->completion);
    }
    request->completion_open = 0;
    request->result_ready = 0;
    free(request->url);
    free(request);
    return response;
}

HttpOpen zstd_http_get(const uint8_t *url, uintptr_t length, int32_t timeout_ms,
                      const uint8_t *ca_file, uintptr_t ca_length, int32_t force_http1) {
    HttpOpen begun = zstd_http_begin(url, length, timeout_ms,
                                     ca_file, ca_length, force_http1, 0);
    if (begun.code != 0) return begun;
    HttpOpen response = zstd_http_finish(begun.handle);
    if (response.code != 0) (void)zstd_http_close(begun.handle);
    return response;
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
        wasi_http_types_result_void_error_code_t completed = {0};
        if (code != 0) {
            completed.is_err = true;
            completed.val.err.tag = WASI_HTTP_TYPES_ERROR_CODE_HTTP_RESPONSE_INCOMPLETE;
        }
        status = wasi_http_types_future_result_void_error_code_write(client->completion, &completed);
        int completion_code = finish_future_write(client->waits, client->completion, status);
        if (code == 0) code = completion_code;
        wasi_http_types_future_result_void_error_code_drop_writable(client->completion);
        client->completion_open = 0;
        if (client->request_completion_open && code == 0) {
            wasi_http_types_result_void_error_code_t transmitted;
            status = wasi_http_types_future_result_void_error_code_read(
                client->request_completion, &transmitted);
            if (status == COMMAND_WAITABLE_STATUS_BLOCKED) {
                uint32_t completed;
                code = wait_for(client->waits, client->request_completion,
                                COMMAND_EVENT_FUTURE_READ, &completed);
                if (code == 0) status = completed;
            }
            if (code == 0 && (COMMAND_WAITABLE_STATE(status) != COMMAND_WAITABLE_COMPLETED ||
                              transmitted.is_err)) code = WASI_ERROR;
        }
        if (client->request_completion_open) {
            wasi_http_types_future_result_void_error_code_drop_readable(client->request_completion);
            client->request_completion_open = 0;
        }
        return (HttpRead){0, code, code == 0};
    }
}
