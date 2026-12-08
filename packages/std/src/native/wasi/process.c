#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <wasi/__generated_wasip3.h>
#include "../subprocess.h"

ProcessOwner zstd_command_new(const uint8_t *text, uintptr_t length) {
    (void)text; (void)length;
    return (ProcessOwner){NULL, ZSTD_SUBPROCESS_UNSUPPORTED};
}
int32_t zstd_command_arg(void *command, const uint8_t *text, uintptr_t length) {
    (void)command; (void)text; (void)length;
    return ZSTD_SUBPROCESS_UNSUPPORTED;
}
int32_t zstd_command_cwd(void *command, const uint8_t *text, uintptr_t length) {
    (void)command; (void)text; (void)length;
    return ZSTD_SUBPROCESS_UNSUPPORTED;
}
void zstd_command_close(void *command) { (void)command; }
ProcessOwner zstd_command_spawn(const void *command, int32_t input, int32_t output, int32_t error) {
    (void)command; (void)input; (void)output; (void)error;
    return (ProcessOwner){NULL, ZSTD_SUBPROCESS_UNSUPPORTED};
}
int32_t zstd_child_id(const void *child) { (void)child; return 0; }
ProcessStatus zstd_child_status(const void *child) {
    (void)child; return (ProcessStatus){0, 0, 0, ZSTD_SUBPROCESS_UNSUPPORTED};
}
ProcessStatus zstd_child_try_wait(void *child) { return zstd_child_status(child); }
ProcessStatus zstd_child_wait(void *child) { return zstd_child_status(child); }
ProcessStatus zstd_child_close(void *child) { return zstd_child_status(child); }
int32_t zstd_child_kill(void *child) { (void)child; return ZSTD_SUBPROCESS_UNSUPPORTED; }
int32_t zstd_child_take_pipe(void *child, int32_t stream) { (void)child; (void)stream; return -1; }
int32_t zstd_child_close_pipe(int32_t fd) { (void)fd; return ZSTD_SUBPROCESS_UNSUPPORTED; }
ProcessTransfer zstd_child_read(int32_t fd, uint8_t *target, uintptr_t length) {
    (void)fd; (void)target; (void)length;
    return (ProcessTransfer){0, ZSTD_SUBPROCESS_UNSUPPORTED};
}
ProcessTransfer zstd_child_write(int32_t fd, uint8_t *source, uintptr_t length) {
    (void)fd; (void)source; (void)length;
    return (ProcessTransfer){0, ZSTD_SUBPROCESS_UNSUPPORTED};
}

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
