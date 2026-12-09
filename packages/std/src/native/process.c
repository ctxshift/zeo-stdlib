#define _GNU_SOURCE
#include "uv.h"
#include "subprocess.h"
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <wchar.h>
#else
#include <stdio.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#include <mach-o/dyld.h>
#else
#include <sys/syscall.h>
#endif
#endif

typedef struct { uintptr_t count; int32_t code; int32_t native_code; } ProcessRead;
typedef struct { uint64_t id; int32_t code; } ThreadId;
enum { READ_OK, READ_ABSENT, READ_SHORT_BUFFER, READ_FAILURE };
enum { INITIAL_EXE_PATH_CAPACITY = 256 };
static ProcessRead ok(uintptr_t count) { return (ProcessRead){count, READ_OK, 0}; }
static ProcessRead absent(void) { return (ProcessRead){0, READ_ABSENT, 0}; }
static ProcessRead short_buffer(uintptr_t required) { return (ProcessRead){required, READ_SHORT_BUFFER, 0}; }
static ProcessRead failure(int32_t code) { return (ProcessRead){0, READ_FAILURE, code}; }

#ifdef _WIN32
static ProcessRead copy_wide_span(const wchar_t *source, size_t length,
                                  uint8_t *target, uintptr_t capacity) {
    if (length > INT32_MAX) return failure(ERROR_INVALID_PARAMETER);
    int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source,
                                      (int)length, NULL, 0, NULL, NULL);
    if (required == 0 && length != 0) return failure((int32_t)GetLastError());
    if ((uintptr_t)required > capacity) return short_buffer((uintptr_t)required);
    if (required != 0 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, source,
                         (int)length, (char *)target, required, NULL, NULL) != required)
        return failure((int32_t)GetLastError());
    return ok((uintptr_t)required);
}

static ProcessRead copy_wide(const wchar_t *source, uint8_t *target, uintptr_t capacity) {
    return copy_wide_span(source, wcslen(source), target, capacity);
}

static int command_space(wchar_t ch) { return ch == L' ' || ch == L'\t'; }

static const wchar_t *skip_command_space(const wchar_t *source) {
    while (command_space(*source)) source++;
    return source;
}

// Scan one argument using the Windows C command-line rules. When output is
// NULL, the same scan finds the decoded length without allocating storage.
static size_t scan_command_arg(const wchar_t **cursor, int first, wchar_t *output) {
    const wchar_t *source = *cursor;
    size_t length = 0;
    int quoted = 0;
    while (*source && (quoted || !command_space(*source))) {
        if (!first && *source == L'\\') {
            const wchar_t *start = source;
            while (*source == L'\\') source++;
            size_t slashes = (size_t)(source - start);
            size_t literal = *source == L'"' ? slashes / 2 : slashes;
            for (size_t i = 0; output && i < literal; i++) output[length + i] = L'\\';
            length += literal;
            if (*source != L'"') continue;
            if (slashes % 2 != 0) {
                if (output) output[length] = *source;
                length++;
                source++;
                continue;
            }
        }
        if (*source == L'"') {
            source++;
            if (first || !quoted || *source != L'"') {
                quoted = !quoted;
                continue;
            }
        }
        if (output) output[length] = *source;
        length++;
        source++;
    }
    *cursor = skip_command_space(source);
    return length;
}

ProcessRead zstd_process_arg_count(void) {
    const wchar_t *cursor = GetCommandLineW();
    scan_command_arg(&cursor, 1, NULL);
    uintptr_t count = 1;
    while (*cursor) {
        scan_command_arg(&cursor, 0, NULL);
        count++;
    }
    return ok(count);
}

ProcessRead zstd_process_arg(uintptr_t index, uint8_t *target, uintptr_t capacity) {
    const wchar_t *cursor = GetCommandLineW();
    for (uintptr_t i = 0; i < index; i++) {
        scan_command_arg(&cursor, i == 0, NULL);
        if (!*cursor) return absent();
    }
    const wchar_t *argument = cursor;
    size_t length = scan_command_arg(&cursor, index == 0, NULL);
    wchar_t local[256];
    wchar_t *wide = length <= sizeof(local) / sizeof(*local) ? local : malloc(length * sizeof(*wide));
    if (!wide) return failure(ERROR_OUTOFMEMORY);
    scan_command_arg(&argument, index == 0, wide);
    ProcessRead result = copy_wide_span(wide, length, target, capacity);
    if (wide != local) free(wide);
    return result;
}

ProcessRead zstd_process_env(uint8_t *name, uintptr_t length,
                             uint8_t *target, uintptr_t capacity) {
    if (length == 0 || length > INT32_MAX || memchr(name, 0, (size_t)length))
        return failure(ERROR_INVALID_PARAMETER);
    int wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                         (const char *)name, (int)length, NULL, 0);
    if (wide_length == 0) return failure((int32_t)GetLastError());
    wchar_t *wide_name = malloc(((size_t)wide_length + 1) * sizeof(wchar_t));
    if (!wide_name) return failure(ERROR_OUTOFMEMORY);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)name,
                        (int)length, wide_name, wide_length);
    wide_name[wide_length] = 0;
    SetLastError(ERROR_SUCCESS);
    DWORD needed = GetEnvironmentVariableW(wide_name, NULL, 0);
    DWORD code = GetLastError();
    if (needed == 0 && code == ERROR_ENVVAR_NOT_FOUND) { free(wide_name); return absent(); }
    if (needed == 0 && code != ERROR_SUCCESS) { free(wide_name); return failure((int32_t)code); }
    wchar_t *value = malloc(((size_t)needed + 1) * sizeof(wchar_t));
    if (!value) { free(wide_name); return failure(ERROR_OUTOFMEMORY); }
    if (needed != 0) {
        DWORD copied = GetEnvironmentVariableW(wide_name, value, needed + 1);
        if (copied == 0 || copied > needed) {
            code = copied == 0 ? GetLastError() : ERROR_INSUFFICIENT_BUFFER;
            free(value); free(wide_name); return failure((int32_t)code);
        }
    }
    free(wide_name);
    if (needed == 0) value[0] = 0;
    ProcessRead result = copy_wide(value, target, capacity);
    free(value);
    return result;
}

ProcessRead zstd_process_cwd(uint8_t *target, uintptr_t capacity) {
    DWORD needed = GetCurrentDirectoryW(0, NULL);
    if (needed == 0) return failure((int32_t)GetLastError());
    wchar_t *path = malloc((size_t)needed * sizeof(wchar_t));
    if (!path) return failure(ERROR_OUTOFMEMORY);
    DWORD length = GetCurrentDirectoryW(needed, path);
    if (length == 0 || length >= needed) {
        DWORD code = GetLastError(); free(path); return failure((int32_t)code);
    }
    ProcessRead result = copy_wide(path, target, capacity);
    free(path);
    return result;
}

ProcessRead zstd_process_exe(uint8_t *target, uintptr_t capacity) {
    for (DWORD size = INITIAL_EXE_PATH_CAPACITY;; size *= 2) {
        wchar_t *path = malloc((size_t)size * sizeof(wchar_t));
        if (!path) return failure(ERROR_OUTOFMEMORY);
        DWORD length = GetModuleFileNameW(NULL, path, size);
        if (length < size) {
            ProcessRead result = length == 0
                ? failure((int32_t)GetLastError()) : copy_wide(path, target, capacity);
            free(path);
            return result;
        }
        free(path);
        if (size > UINT32_MAX / 2 || size > SIZE_MAX / sizeof(wchar_t) / 2) {
            return failure(ERROR_FILENAME_EXCED_RANGE);
        }
    }
}
#else
static ProcessRead copy_bytes(const char *source, size_t length,
                              uint8_t *target, uintptr_t capacity) {
    if (length > capacity) return short_buffer((uintptr_t)length);
    if (length != 0) memcpy(target, source, length);
    return ok((uintptr_t)length);
}

#ifdef __APPLE__
ProcessRead zstd_process_arg_count(void) {
    return ok((uintptr_t)*_NSGetArgc());
}

ProcessRead zstd_process_arg(uintptr_t index, uint8_t *target, uintptr_t capacity) {
    if (index >= (uintptr_t)*_NSGetArgc()) return absent();
    const char *arg = (*_NSGetArgv())[index];
    return copy_bytes(arg, strlen(arg), target, capacity);
}
#else
ProcessRead zstd_process_arg_count(void) {
    FILE *file = fopen("/proc/self/cmdline", "rb");
    if (!file) return failure(errno);
    uintptr_t count = 0;
    int byte;
    while ((byte = fgetc(file)) != EOF) if (byte == 0) count++;
    int code = ferror(file) ? errno : 0;
    fclose(file);
    return code ? failure(code) : ok(count);
}

ProcessRead zstd_process_arg(uintptr_t index, uint8_t *target, uintptr_t capacity) {
    FILE *file = fopen("/proc/self/cmdline", "rb");
    if (!file) return failure(errno);
    char *line = NULL;
    size_t allocated = 0;
    ProcessRead result = absent();
    for (uintptr_t current = 0; current <= index; ++current) {
        ssize_t length = getdelim(&line, &allocated, 0, file);
        if (length < 0) {
            if (ferror(file)) result = failure(errno);
            break;
        }
        if (current == index) {
            result = copy_bytes(line, (size_t)length - 1, target, capacity);
            break;
        }
    }
    free(line);
    fclose(file);
    return result;
}
#endif

ProcessRead zstd_process_env(uint8_t *name, uintptr_t length,
                             uint8_t *target, uintptr_t capacity) {
    if (length == 0 || length == SIZE_MAX || memchr(name, 0, (size_t)length))
        return failure(EINVAL);
    char *key = malloc((size_t)length + 1);
    if (!key) return failure(ENOMEM);
    memcpy(key, name, (size_t)length);
    key[length] = 0;
    const char *value = getenv(key);
    ProcessRead result = value ? copy_bytes(value, strlen(value), target, capacity) : absent();
    free(key);
    return result;
}

ProcessRead zstd_process_cwd(uint8_t *target, uintptr_t capacity) {
    char *path = getcwd(NULL, 0);
    if (!path) return failure(errno);
    ProcessRead result = copy_bytes(path, strlen(path), target, capacity);
    free(path);
    return result;
}

ProcessRead zstd_process_exe(uint8_t *target, uintptr_t capacity) {
#ifdef __APPLE__
    uint32_t size = 0;
    char probe[1];
    if (_NSGetExecutablePath(probe, &size) == 0 || size == 0) return failure(EIO);
    char *path = malloc(size);
    if (!path) return failure(ENOMEM);
    ProcessRead result = _NSGetExecutablePath(path, &size) == 0
        ? copy_bytes(path, strlen(path), target, capacity) : failure(ENAMETOOLONG);
    free(path);
    return result;
#else
    for (size_t size = INITIAL_EXE_PATH_CAPACITY;; size *= 2) {
        char *path = malloc(size);
        if (!path) return failure(ENOMEM);
        ssize_t length = readlink("/proc/self/exe", path, size);
        if (length < 0 || (size_t)length < size) {
            ProcessRead result = length < 0
                ? failure(errno) : copy_bytes(path, (size_t)length, target, capacity);
            free(path);
            return result;
        }
        free(path);
        if (size > SIZE_MAX / 2) return failure(ENAMETOOLONG);
    }
#endif
}
#endif

ThreadId zstd_thread_current_id(void) {
#ifdef _WIN32
    return (ThreadId){GetCurrentThreadId(), 0};
#elif defined(__APPLE__)
    uint64_t id = 0;
    int code = pthread_threadid_np(NULL, &id);
    return (ThreadId){id, code};
#else
    long id = syscall(SYS_gettid);
    if (id < 0) return (ThreadId){0, errno};
    return (ThreadId){(uint64_t)id, 0};
#endif
}

uintptr_t zstd_thread_available_parallelism(void) {
#ifdef _WIN32
    DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    // On single-group systems the affinity mask describes the whole process.
    if (GetActiveProcessorGroupCount() == 1) {
        DWORD_PTR mask, system_mask;
        if (GetProcessAffinityMask(GetCurrentProcess(), &mask, &system_mask) && mask != 0) {
            uintptr_t available = 0;
            while (mask) {
                mask &= mask - 1;
                available++;
            }
            return available;
        }
    }
    if (count != 0) return count;
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors;
#else
    return uv_available_parallelism();
#endif
}

enum { PROCESS_STDIN, PROCESS_STDOUT, PROCESS_STDERR, PROCESS_STREAMS };
enum { PROCESS_INHERIT, PROCESS_NULL, PROCESS_PIPE };
enum { INITIAL_ARGUMENT_SLOTS = 4, NO_PROCESS_FD = -1 };

typedef struct {
    char **args;
    size_t count;
    size_t capacity;
    char *cwd;
} Command;

typedef struct {
    uv_loop_t loop;
    uv_process_t process;
    int fds[PROCESS_STREAMS];
    ProcessStatus status;
} ChildProcess;

static char *copy_process_text(const uint8_t *text, uintptr_t length) {
    if (length == SIZE_MAX) return NULL;
    char *copy = malloc((size_t)length + 1);
    if (!copy) return NULL;
    if (length != 0) memcpy(copy, text, (size_t)length);
    copy[length] = 0;
    return copy;
}

int32_t zstd_command_arg(Command *command, const uint8_t *text, uintptr_t length) {
    if (command->count == command->capacity - 1) {
        if (command->capacity > SIZE_MAX / sizeof(*command->args) / 2) return UV_ENOMEM;
        size_t next = command->capacity * 2;
        char **args = realloc(command->args, next * sizeof(*args));
        if (!args) return UV_ENOMEM;
        command->args = args;
        command->capacity = next;
    }
    char *arg = copy_process_text(text, length);
    if (!arg) return UV_ENOMEM;
    command->args[command->count++] = arg;
    command->args[command->count] = NULL;
    return 0;
}

void zstd_command_close(Command *command) {
    for (size_t i = 0; i < command->count; ++i) free(command->args[i]);
    free(command->args);
    free(command->cwd);
    free(command);
}

ProcessOwner zstd_command_new(const uint8_t *text, uintptr_t length) {
    Command *command = calloc(1, sizeof(*command));
    if (!command) return (ProcessOwner){NULL, UV_ENOMEM};
    command->capacity = INITIAL_ARGUMENT_SLOTS;
    command->args = calloc(command->capacity, sizeof(*command->args));
    int code = command->args ? zstd_command_arg(command, text, length) : UV_ENOMEM;
    if (code == 0) return (ProcessOwner){command, 0};
    zstd_command_close(command);
    return (ProcessOwner){NULL, code};
}

int32_t zstd_command_cwd(Command *command, const uint8_t *text, uintptr_t length) {
    char *cwd = copy_process_text(text, length);
    if (!cwd) return UV_ENOMEM;
    free(command->cwd);
    command->cwd = cwd;
    return 0;
}

int32_t zstd_child_close_pipe(int32_t fd) {
    if (fd == NO_PROCESS_FD) return 0;
    uv_fs_t request;
    int code = uv_fs_close(NULL, &request, fd, NULL);
    uv_fs_req_cleanup(&request);
    return code;
}

static int configure_stdio(uv_stdio_container_t *slot, int stream, int mode, int *parent, int *child) {
    if (mode == PROCESS_NULL) {
        slot->flags = UV_IGNORE;
        return 0;
    }
    slot->flags = UV_INHERIT_FD;
    if (mode == PROCESS_INHERIT) {
        slot->data.fd = stream;
        return 0;
    }
    uv_file ends[2];
    int code = uv_pipe(ends, 0, 0);
    if (code != 0) return code;
    int input = stream == PROCESS_STDIN;
    *parent = ends[input ? 1 : 0];
    *child = ends[input ? 0 : 1];
    slot->data.fd = *child;
    return 0;
}

static void child_exited(uv_process_t *process, int64_t exit_code, int signal) {
    ChildProcess *child = process->data;
    child->status = (ProcessStatus){exit_code, signal, 1, 0};
    uv_close((uv_handle_t *)process, NULL);
}

static void close_spawn_handle(uv_handle_t *handle, void *arg) {
    (void)arg;
    if (!uv_is_closing(handle)) uv_close(handle, NULL);
}

ProcessOwner zstd_command_spawn(const Command *command, int32_t input, int32_t output, int32_t error) {
    ChildProcess *child = calloc(1, sizeof(*child));
    if (!child) return (ProcessOwner){NULL, UV_ENOMEM};
    int code = uv_loop_init(&child->loop);
    if (code != 0) { free(child); return (ProcessOwner){NULL, code}; }
    uv_stdio_container_t stdio[PROCESS_STREAMS] = {0};
    const int modes[PROCESS_STREAMS] = {input, output, error};
    int child_fds[PROCESS_STREAMS];
    for (int i = 0; i < PROCESS_STREAMS; ++i) {
        child_fds[i] = NO_PROCESS_FD;
        child->fds[i] = NO_PROCESS_FD;
    }
    for (int i = 0; i < PROCESS_STREAMS && code == 0; ++i) {
        code = configure_stdio(&stdio[i], i, modes[i], &child->fds[i], &child_fds[i]);
    }
    if (code == 0) {
        uv_process_options_t options = {0};
        options.file = command->args[0];
        options.args = command->args;
        options.cwd = command->cwd;
        options.stdio = stdio;
        options.stdio_count = PROCESS_STREAMS;
        options.exit_cb = child_exited;
        code = uv_spawn(&child->loop, &child->process, &options);
        child->process.data = child;
    }
    for (int i = 0; i < PROCESS_STREAMS; ++i) zstd_child_close_pipe(child_fds[i]);
    if (code == 0) return (ProcessOwner){child, 0};
    for (int i = 0; i < PROCESS_STREAMS; ++i) zstd_child_close_pipe(child->fds[i]);
    uv_walk(&child->loop, close_spawn_handle, NULL);
    uv_run(&child->loop, UV_RUN_DEFAULT);
    uv_loop_close(&child->loop);
    free(child);
    return (ProcessOwner){NULL, code};
}

int32_t zstd_child_id(const ChildProcess *child) { return (int32_t)uv_process_get_pid(&child->process); }
ProcessStatus zstd_child_status(const ChildProcess *child) { return child->status; }

ProcessStatus zstd_child_try_wait(ChildProcess *child) {
    uv_run(&child->loop, UV_RUN_NOWAIT);
    return child->status;
}

int32_t zstd_child_take_pipe(ChildProcess *child, int32_t stream) {
    int fd = child->fds[stream];
    child->fds[stream] = NO_PROCESS_FD;
    return fd;
}

ProcessStatus zstd_child_wait(ChildProcess *child) {
    int code = zstd_child_close_pipe(zstd_child_take_pipe(child, PROCESS_STDIN));
    if (code != 0) return (ProcessStatus){0, 0, 0, code};
    uv_run(&child->loop, UV_RUN_DEFAULT);
    return child->status;
}

int32_t zstd_child_kill(ChildProcess *child) {
    if (zstd_child_try_wait(child).done) return 0;
    return uv_process_kill(&child->process, SIGKILL);
}

ProcessStatus zstd_child_close(ChildProcess *child) {
    int code = 0;
    for (int i = 0; i < PROCESS_STREAMS; ++i) {
        int closed = zstd_child_close_pipe(child->fds[i]);
        if (code == 0) code = closed;
    }
    uv_run(&child->loop, UV_RUN_DEFAULT);
    ProcessStatus status = child->status;
    int loop_closed = uv_loop_close(&child->loop);
    status.code = code != 0 ? code : loop_closed;
    free(child);
    return status;
}

static ProcessTransfer pipe_transfer(int32_t fd, uint8_t *bytes, uintptr_t length, int writing) {
    if (length == 0) return (ProcessTransfer){0, 0};
    if (length > INT_MAX) length = INT_MAX;
    uv_buf_t buffer = uv_buf_init((char *)bytes, (unsigned int)length);
    uv_fs_t request;
    int result = writing ? uv_fs_write(NULL, &request, fd, &buffer, 1, -1, NULL)
                         : uv_fs_read(NULL, &request, fd, &buffer, 1, -1, NULL);
    uv_fs_req_cleanup(&request);
    return result < 0 ? (ProcessTransfer){0, result} : (ProcessTransfer){(uintptr_t)result, 0};
}

ProcessTransfer zstd_child_read(int32_t fd, uint8_t *target, uintptr_t length) {
    return pipe_transfer(fd, target, length, 0);
}

ProcessTransfer zstd_child_write(int32_t fd, uint8_t *source, uintptr_t length) {
#ifdef _WIN32
    return pipe_transfer(fd, source, length, 1);
#else
    sigset_t mask, previous, pending;
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);
    int code = pthread_sigmask(SIG_BLOCK, &mask, &previous);
    if (code != 0) return (ProcessTransfer){0, uv_translate_sys_error(code)};
    if (sigpending(&pending) != 0) {
        code = errno;
        pthread_sigmask(SIG_SETMASK, &previous, NULL);
        return (ProcessTransfer){0, uv_translate_sys_error(code)};
    }
    int already_pending = sigismember(&pending, SIGPIPE);
    ProcessTransfer result = pipe_transfer(fd, source, length, 1);
    // Consume only the signal generated by this write, without changing the handler.
    if (result.code == UV_EPIPE && !already_pending && sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE)) {
        int ignored;
        sigwait(&mask, &ignored);
    }
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    return result;
#endif
}
