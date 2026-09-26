#include "service.h"
#include <stdint.h>
#include <string.h>

typedef struct { uintptr_t count; int32_t code; int32_t eof; } NativeRead;
enum { BAD_INPUT = -1, TOO_SMALL = -2, CANCELLED = -6, BODY_ERROR = -100 };

typedef struct {
    service_waitable_set_t waits;
    wasi_http_types_own_request_t request;
    int request_open;
    wasi_http_types_stream_u8_t input;
    int input_open;
    wasi_http_types_future_result_option_own_trailers_error_code_t input_trailers;
    int input_trailers_open;
    wasi_http_types_future_result_void_error_code_writer_t input_completion;
    int input_completion_open;
    wasi_http_types_own_fields_t output_headers;
    int output_headers_open;
    wasi_http_types_stream_u8_writer_t output;
    int output_open;
    wasi_http_types_future_result_option_own_trailers_error_code_writer_t output_trailers;
    int output_trailers_open;
    wasi_http_types_future_result_void_error_code_t output_completion;
    int output_completion_open;
    int replied;
    int finished;
} Exchange;

extern int32_t http_service_main(void *exchange);

static int wait_for(Exchange *exchange, uint32_t handle, service_event_code_t expected,
                    uint32_t *status) {
    service_waitable_join(handle, exchange->waits);
    service_event_t event;
    service_waitable_set_wait(exchange->waits, &event);
    service_waitable_join(handle, 0);
    *status = event.code;
    return event.event == expected && event.waitable == handle ? 0 : CANCELLED;
}

static int completed(Exchange *exchange, uint32_t handle, service_event_code_t event,
                     service_waitable_status_t status) {
    if (status == SERVICE_WAITABLE_STATUS_BLOCKED) {
        uint32_t resumed;
        int code = wait_for(exchange, handle, event, &resumed);
        if (code != 0) return code;
        status = resumed;
    }
    return SERVICE_WAITABLE_STATE(status) == SERVICE_WAITABLE_COMPLETED ? 0 : CANCELLED;
}

static int complete_input(Exchange *exchange, int error) {
    if (!exchange->input_completion_open) return error;
    wasi_http_types_result_void_error_code_t result = {0};
    if (error != 0) {
        result.is_err = true;
        result.val.err.tag = WASI_HTTP_TYPES_ERROR_CODE_HTTP_REQUEST_BODY_SIZE;
    }
    service_waitable_status_t status =
        wasi_http_types_future_result_void_error_code_write(exchange->input_completion, &result);
    int code = completed(exchange, exchange->input_completion, SERVICE_EVENT_FUTURE_WRITE, status);
    wasi_http_types_future_result_void_error_code_drop_writable(exchange->input_completion);
    exchange->input_completion_open = 0;
    return error != 0 ? error : code;
}

int32_t zstd_service_method(void *handle) {
    Exchange *exchange = handle;
    if (exchange == NULL || !exchange->request_open) return BAD_INPUT;
    wasi_http_types_method_t method;
    wasi_http_types_method_request_get_method(
        wasi_http_types_borrow_request(exchange->request), &method);
    int32_t code = method.tag;
    wasi_http_types_method_free(&method);
    return code;
}

NativeRead zstd_service_path(void *handle, uint8_t *target, uintptr_t capacity) {
    Exchange *exchange = handle;
    if (exchange == NULL || !exchange->request_open || target == NULL)
        return (NativeRead){0, BAD_INPUT, 0};
    service_string_t path;
    int present = wasi_http_types_method_request_get_path_with_query(
        wasi_http_types_borrow_request(exchange->request), &path);
    if (!present) return (NativeRead){0, 0, 1};
    size_t length = path.len;
    int code = length <= capacity ? 0 : TOO_SMALL;
    if (code == 0) memcpy(target, path.ptr, length);
    service_string_free(&path);
    return (NativeRead){code == 0 ? length : 0, code, 0};
}

NativeRead zstd_service_request_header(void *handle, const uint8_t *name,
                                       uintptr_t name_length, uint8_t *target,
                                       uintptr_t capacity) {
    Exchange *exchange = handle;
    if (exchange == NULL || !exchange->request_open || name == NULL ||
        name_length == 0 || target == NULL) return (NativeRead){0, BAD_INPUT, 0};
    wasi_http_types_own_headers_t headers = wasi_http_types_method_request_get_headers(
        wasi_http_types_borrow_request(exchange->request));
    wasi_http_types_field_name_t key = {(uint8_t *)name, name_length};
    wasi_http_types_list_field_value_t values;
    wasi_http_types_method_fields_get(wasi_http_types_borrow_fields(headers), &key, &values);
    NativeRead result = {0, 0, values.len == 0};
    if (values.len != 0) {
        if (values.ptr[0].len > capacity) result.code = TOO_SMALL;
        else {
            memcpy(target, values.ptr[0].ptr, values.ptr[0].len);
            result.count = values.ptr[0].len;
        }
    }
    wasi_http_types_list_field_value_free(&values);
    wasi_http_types_fields_drop_own(headers);
    return result;
}

NativeRead zstd_service_read(void *handle, uint8_t *target, uintptr_t capacity) {
    Exchange *exchange = handle;
    if (exchange == NULL || target == NULL || capacity == 0 || exchange->replied)
        return (NativeRead){0, BAD_INPUT, 0};
    if (exchange->request_open) {
        wasi_http_types_future_result_void_error_code_t completion =
            wasi_http_types_future_result_void_error_code_new(&exchange->input_completion);
        exchange->input_completion_open = 1;
        wasi_http_types_tuple2_stream_u8_future_result_option_own_trailers_error_code_t body;
        wasi_http_types_static_request_consume_body(exchange->request, completion, &body);
        exchange->request_open = 0;
        exchange->input = body.f0;
        exchange->input_open = 1;
        exchange->input_trailers = body.f1;
        exchange->input_trailers_open = 1;
    }
    if (!exchange->input_open) return (NativeRead){0, 0, 1};
    service_waitable_status_t status = wasi_http_types_stream_u8_read(
        exchange->input, target, capacity);
    if (status == SERVICE_WAITABLE_STATUS_BLOCKED) {
        uint32_t resumed;
        int code = wait_for(exchange, exchange->input, SERVICE_EVENT_STREAM_READ, &resumed);
        if (code != 0) return (NativeRead){0, code, 0};
        status = resumed;
    }
    if (SERVICE_WAITABLE_STATE(status) == SERVICE_WAITABLE_COMPLETED)
        return (NativeRead){SERVICE_WAITABLE_COUNT(status), 0, 0};
    if (SERVICE_WAITABLE_STATE(status) != SERVICE_WAITABLE_DROPPED)
        return (NativeRead){0, CANCELLED, 0};
    wasi_http_types_stream_u8_drop_readable(exchange->input);
    exchange->input_open = 0;
    wasi_http_types_result_option_own_trailers_error_code_t trailers;
    status = wasi_http_types_future_result_option_own_trailers_error_code_read(
        exchange->input_trailers, &trailers);
    if (status == SERVICE_WAITABLE_STATUS_BLOCKED) {
        uint32_t resumed;
        int code = wait_for(exchange, exchange->input_trailers,
                            SERVICE_EVENT_FUTURE_READ, &resumed);
        if (code != 0) return (NativeRead){0, code, 0};
        status = resumed;
    }
    wasi_http_types_future_result_option_own_trailers_error_code_drop_readable(
        exchange->input_trailers);
    exchange->input_trailers_open = 0;
    int code = SERVICE_WAITABLE_STATE(status) == SERVICE_WAITABLE_COMPLETED &&
               !trailers.is_err ? 0 : BODY_ERROR;
    if (SERVICE_WAITABLE_STATE(status) == SERVICE_WAITABLE_COMPLETED) {
        if (!trailers.is_err && trailers.val.ok.is_some)
            wasi_http_types_fields_drop_own(trailers.val.ok.val);
        wasi_http_types_result_option_own_trailers_error_code_free(&trailers);
    }
    code = complete_input(exchange, code);
    return (NativeRead){0, code, code == 0};
}

int32_t zstd_service_header(void *handle, const uint8_t *name, uintptr_t name_length,
                            const uint8_t *value, uintptr_t value_length) {
    Exchange *exchange = handle;
    if (exchange == NULL || !exchange->output_headers_open || name == NULL ||
        name_length == 0 || value == NULL) return BAD_INPUT;
    for (size_t i = 0; i < name_length; i++)
        if (name[i] == '\r' || name[i] == '\n' || name[i] == ':') return BAD_INPUT;
    for (size_t i = 0; i < value_length; i++)
        if (value[i] == '\r' || value[i] == '\n') return BAD_INPUT;
    wasi_http_types_field_name_t key = {(uint8_t *)name, name_length};
    wasi_http_types_field_value_t data = {(uint8_t *)value, value_length};
    wasi_http_types_header_error_t error;
    return wasi_http_types_method_fields_append(
        wasi_http_types_borrow_fields(exchange->output_headers), &key, &data, &error)
        ? 0 : BAD_INPUT;
}

int32_t zstd_service_reply(void *handle, int32_t status) {
    Exchange *exchange = handle;
    if (exchange == NULL || exchange->replied || status < 100 || status > 599)
        return BAD_INPUT;
    wasi_http_types_stream_u8_t body = wasi_http_types_stream_u8_new(&exchange->output);
    exchange->output_open = 1;
    wasi_http_types_future_result_option_own_trailers_error_code_t trailers =
        wasi_http_types_future_result_option_own_trailers_error_code_new(&exchange->output_trailers);
    exchange->output_trailers_open = 1;
    wasi_http_types_tuple2_own_response_future_result_void_error_code_t response;
    wasi_http_types_static_response_new(exchange->output_headers, &body, trailers, &response);
    exchange->output_headers_open = 0;
    if (!wasi_http_types_method_response_set_status_code(
            wasi_http_types_borrow_response(response.f0), (uint16_t)status))
        return BAD_INPUT;
    exchange->output_completion = response.f1;
    exchange->output_completion_open = 1;
    exports_wasi_http_handler_result_own_response_error_code_t result = {
        .is_err = false, .val.ok = response.f0};
    exports_wasi_http_handler_handle_return(result);
    exchange->replied = 1;
    return 0;
}

NativeRead zstd_service_write(void *handle, const uint8_t *source, uintptr_t length) {
    Exchange *exchange = handle;
    if (exchange == NULL || !exchange->output_open || source == NULL || length == 0)
        return (NativeRead){0, BAD_INPUT, 0};
    service_waitable_status_t status = wasi_http_types_stream_u8_write(
        exchange->output, source, length);
    if (status == SERVICE_WAITABLE_STATUS_BLOCKED) {
        uint32_t resumed;
        int code = wait_for(exchange, exchange->output, SERVICE_EVENT_STREAM_WRITE, &resumed);
        if (code != 0) return (NativeRead){0, code, 0};
        status = resumed;
    }
    if (SERVICE_WAITABLE_STATE(status) != SERVICE_WAITABLE_COMPLETED)
        return (NativeRead){0, CANCELLED, 0};
    return (NativeRead){SERVICE_WAITABLE_COUNT(status), 0, 0};
}

int32_t zstd_service_finish(void *handle) {
    Exchange *exchange = handle;
    if (exchange == NULL || !exchange->replied || exchange->finished) return BAD_INPUT;
    if (exchange->output_open) {
        wasi_http_types_stream_u8_drop_writable(exchange->output);
        exchange->output_open = 0;
    }
    wasi_http_types_result_option_own_trailers_error_code_t empty = {0};
    service_waitable_status_t status =
        wasi_http_types_future_result_option_own_trailers_error_code_write(
            exchange->output_trailers, &empty);
    int code = completed(exchange, exchange->output_trailers, SERVICE_EVENT_FUTURE_WRITE, status);
    wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(
        exchange->output_trailers);
    exchange->output_trailers_open = 0;
    exchange->finished = 1;
    return code;
}

static void cleanup(Exchange *exchange) {
    if (exchange->request_open) wasi_http_types_request_drop_own(exchange->request);
    if (exchange->input_open) wasi_http_types_stream_u8_drop_readable(exchange->input);
    if (exchange->input_trailers_open)
        wasi_http_types_future_result_option_own_trailers_error_code_drop_readable(
            exchange->input_trailers);
    (void)complete_input(exchange, BODY_ERROR);
    if (exchange->output_headers_open) wasi_http_types_fields_drop_own(exchange->output_headers);
    if (exchange->output_open) wasi_http_types_stream_u8_drop_writable(exchange->output);
    if (exchange->output_trailers_open) {
        wasi_http_types_result_option_own_trailers_error_code_t failed = {0};
        failed.is_err = true;
        failed.val.err.tag = WASI_HTTP_TYPES_ERROR_CODE_HTTP_RESPONSE_INCOMPLETE;
        service_waitable_status_t status =
            wasi_http_types_future_result_option_own_trailers_error_code_write(
                exchange->output_trailers, &failed);
        (void)completed(exchange, exchange->output_trailers, SERVICE_EVENT_FUTURE_WRITE, status);
        wasi_http_types_future_result_option_own_trailers_error_code_drop_writable(
            exchange->output_trailers);
    }
    if (exchange->output_completion_open)
        wasi_http_types_future_result_void_error_code_drop_readable(exchange->output_completion);
    service_waitable_set_drop(exchange->waits);
}

service_callback_code_t exports_wasi_http_handler_handle(
    exports_wasi_http_handler_own_request_t request) {
    Exchange exchange = {0};
    exchange.waits = service_waitable_set_new();
    exchange.request = request;
    exchange.request_open = 1;
    exchange.output_headers = wasi_http_types_constructor_fields();
    exchange.output_headers_open = 1;
    int32_t code = http_service_main(&exchange);
    if (!exchange.replied) {
        (void)zstd_service_reply(&exchange, code == 0 ? 200 : 500);
    }
    if (exchange.replied && !exchange.finished) (void)zstd_service_finish(&exchange);
    cleanup(&exchange);
    return SERVICE_CALLBACK_CODE_EXIT;
}

service_callback_code_t exports_wasi_http_handler_handle_callback(service_event_t *event) {
    (void)event;
    return SERVICE_CALLBACK_CODE_EXIT;
}
