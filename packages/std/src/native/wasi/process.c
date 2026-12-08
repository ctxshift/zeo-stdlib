#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <wasi/__generated_wasip3.h>

typedef struct { uintptr_t count; int32_t code; int32_t native_code; } ProcessRead;
enum { READ_OK, READ_ABSENT, READ_SHORT_BUFFER, READ_FAILURE };

ProcessRead zstd_process_exe(uint8_t *target, uintptr_t capacity) {
    (void)target;
    (void)capacity;
    return (ProcessRead){0, READ_ABSENT, 0};
}

static ProcessRead copy(const uint8_t *source, size_t length,
                        uint8_t *target, uintptr_t capacity) {
    if (length > capacity) return (ProcessRead){length, READ_SHORT_BUFFER, 0};
    if (length != 0) memcpy(target, source, length);
    return (ProcessRead){length, READ_OK, 0};
}

ProcessRead zstd_process_arg_count(void) {
    wasip3_list_string_t arguments = {0};
    environment_get_arguments(&arguments);
    ProcessRead result = {arguments.len, READ_OK, 0};
    wasip3_list_string_free(&arguments);
    return result;
}

ProcessRead zstd_process_arg(uintptr_t index, uint8_t *target, uintptr_t capacity) {
    wasip3_list_string_t arguments = {0};
    environment_get_arguments(&arguments);
    ProcessRead result = {0, READ_ABSENT, 0};
    if (index < arguments.len) {
        wasip3_string_t value = arguments.ptr[index];
        result = copy(value.ptr, value.len, target, capacity);
    }
    wasip3_list_string_free(&arguments);
    return result;
}

ProcessRead zstd_process_env(uint8_t *name, uintptr_t length,
                             uint8_t *target, uintptr_t capacity) {
    if (!name || length == 0 || memchr(name, 0, length))
        return (ProcessRead){0, READ_FAILURE, EINVAL};
    wasip3_list_tuple2_string_string_t values = {0};
    environment_get_environment(&values);
    ProcessRead result = {0, READ_ABSENT, 0};
    for (size_t index = 0; index < values.len; index++) {
        wasip3_string_t key = values.ptr[index].f0;
        if (key.len == length && memcmp(key.ptr, name, length) == 0) {
            wasip3_string_t value = values.ptr[index].f1;
            result = copy(value.ptr, value.len, target, capacity);
            break;
        }
    }
    wasip3_list_tuple2_string_string_free(&values);
    return result;
}

ProcessRead zstd_process_cwd(uint8_t *target, uintptr_t capacity) {
    wasip3_string_t path = {0};
    if (!environment_get_initial_cwd(&path))
        return (ProcessRead){0, READ_ABSENT, 0};
    ProcessRead result = copy(path.ptr, path.len, target, capacity);
    // The generated WIT import transfers the returned string to the guest.
    wasip3_string_free(&path);
    return result;
}
