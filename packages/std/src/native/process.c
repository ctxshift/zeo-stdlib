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
#include "subprocess_windows.h"
#else
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>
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
enum { READ_OK, READ_ABSENT, READ_SHORT_BUFFER, READ_FAILURE, READ_INVALID_TEXT };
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
        SetLastError(ERROR_SUCCESS);
        DWORD copied = GetEnvironmentVariableW(wide_name, value, needed + 1);
        code = GetLastError();
        if (copied > needed || (copied == 0 && code != ERROR_SUCCESS)) {
            if (copied > needed) code = ERROR_INSUFFICIENT_BUFFER;
            if (code == ERROR_ENVVAR_NOT_FOUND) {
                free(value); free(wide_name); return absent();
            }
            free(value); free(wide_name); return failure((int32_t)code);
        }
        value[copied] = 0;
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

#ifdef _WIN32
typedef wchar_t EnvChar;
#define env_length wcslen
#define env_find wcschr
static SRWLOCK process_spawn_lock = SRWLOCK_INIT;

static int same_env_key(const EnvChar *a, size_t a_len, const EnvChar *b, size_t b_len) {
    return CompareStringOrdinal(a, (int)a_len, b, (int)b_len, TRUE) == CSTR_EQUAL;
}

static int compare_env_entries(const void *left, const void *right) {
    const EnvChar *a = *(const EnvChar *const *)left;
    const EnvChar *b = *(const EnvChar *const *)right;
    const EnvChar *a_end = wcschr(a + (*a == L'='), L'=');
    const EnvChar *b_end = wcschr(b + (*b == L'='), L'=');
    int a_len = (int)(a_end ? (size_t)(a_end - a) : wcslen(a));
    int b_len = (int)(b_end ? (size_t)(b_end - b) : wcslen(b));
    return CompareStringOrdinal(a, a_len, b, b_len, TRUE) - CSTR_EQUAL;
}
#else
typedef char EnvChar;
#define env_length strlen
#define env_find strchr

static char **host_environment(void) {
#ifdef __APPLE__
    return *_NSGetEnviron();
#else
    return environ;
#endif
}

static int same_env_key(const EnvChar *a, size_t a_len, const EnvChar *b, size_t b_len) {
    return a_len == b_len && memcmp(a, b, a_len) == 0;
}
#endif

ProcessRead zstd_process_env_count(void) {
    uintptr_t count = 0;
#ifdef _WIN32
    wchar_t *block = GetEnvironmentStringsW();
    if (!block) return failure((int32_t)GetLastError());
    for (const wchar_t *entry = block; *entry; entry += wcslen(entry) + 1) {
        if (*entry != L'=') ++count;
    }
    FreeEnvironmentStringsW(block);
#else
    char **entries = host_environment();
    while (entries && entries[count]) ++count;
#endif
    return ok(count);
}

ProcessRead zstd_process_env_entry(uintptr_t index, uint8_t *target, uintptr_t capacity) {
#ifdef _WIN32
    wchar_t *block = GetEnvironmentStringsW();
    if (!block) return failure((int32_t)GetLastError());
    ProcessRead result = absent();
    for (const wchar_t *entry = block; *entry; entry += wcslen(entry) + 1) {
        if (*entry == L'=') continue; // Per-drive current directories are not variables.
        if (index-- == 0) {
            result = copy_wide(entry, target, capacity);
            if (result.native_code == ERROR_NO_UNICODE_TRANSLATION)
                result = (ProcessRead){0, READ_INVALID_TEXT, 0};
            break;
        }
    }
    FreeEnvironmentStringsW(block);
    return result;
#else
    for (char **entry = host_environment(); entry && *entry; ++entry) {
        if (index-- == 0) return copy_bytes(*entry, strlen(*entry), target, capacity);
    }
    return absent();
#endif
}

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

#ifndef _WIN32
enum { PROCESS_STDIN, PROCESS_STDOUT, PROCESS_STDERR, PROCESS_STREAMS };
enum { PROCESS_INHERIT, PROCESS_NULL, PROCESS_PIPE };
#endif
enum { INITIAL_ARGUMENT_SLOTS = 4, NO_PROCESS_FD = -1 };

typedef struct {
    EnvChar *entry;
    size_t key_length;
    int remove;
} EnvEdit;

typedef struct {
    char **args;
    size_t count;
    size_t capacity;
    char *cwd;
    EnvEdit *edits;
    size_t edit_count;
    int env_cleared;
    int grouped;
} Command;

typedef struct {
    uv_loop_t loop;
    uv_process_t process;
    int fds[PROCESS_STREAMS];
    ProcessStatus status;
    int grouped;
    int32_t pid;
#ifdef _WIN32
    WindowsChild windows;
#endif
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
    for (size_t i = 0; i < command->edit_count; ++i) free(command->edits[i].entry);
    free(command->edits);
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

int32_t zstd_command_env(Command *command, const uint8_t *key, uintptr_t key_length,
                         const uint8_t *value, uintptr_t value_length, int32_t remove) {
    if (key_length > SIZE_MAX - 2 || value_length > SIZE_MAX - key_length - 2) return UV_ENOMEM;
    char *text = malloc(key_length + value_length + 2);
    if (!text) return UV_ENOMEM;
    memcpy(text, key, key_length);
    size_t length = key_length;
    if (!remove) {
        text[length++] = '=';
        if (value_length != 0) memcpy(text + length, value, value_length);
        length += value_length;
    }
    text[length] = 0;
    EnvChar *entry;
#ifdef _WIN32
    int code = zstd_windows_widen(text, &entry);
    free(text);
    if (code != 0) return code;
#else
    entry = text;
#endif
    size_t key_units = remove ? env_length(entry) : (size_t)(env_find(entry, '=') - entry);
    EnvEdit edit = {entry, key_units, remove};
    for (size_t i = 0; i < command->edit_count; ++i) {
        EnvEdit *previous = &command->edits[i];
        if (same_env_key(previous->entry, previous->key_length, entry, key_units)) {
            free(previous->entry);
            *previous = edit;
            return 0;
        }
    }
    if (command->edit_count >= SIZE_MAX / sizeof(edit)) { free(entry); return UV_ENOMEM; }
    EnvEdit *edits = realloc(command->edits, (command->edit_count + 1) * sizeof(edit));
    if (!edits) { free(entry); return UV_ENOMEM; }
    command->edits = edits;
    edits[command->edit_count++] = edit;
    return 0;
}

int32_t zstd_command_env_clear(Command *command) {
    for (size_t i = 0; i < command->edit_count; ++i) free(command->edits[i].entry);
    command->edit_count = 0;
    command->env_cleared = 1;
    return 0;
}

int32_t zstd_command_process_group(Command *command, int32_t enabled) {
    command->grouped = enabled != 0;
    return 0;
}

static int inherited_entry_kept(const Command *command, const EnvChar *entry) {
    if (*entry == '=') return 1;
    const EnvChar *separator = env_find(entry, '=');
    if (!separator) return 1;
    size_t key_length = (size_t)(separator - entry);
    for (size_t i = 0; i < command->edit_count; ++i) {
        const EnvEdit *edit = &command->edits[i];
        if (same_env_key(entry, key_length, edit->entry, edit->key_length)) return 0;
    }
    return 1;
}

static EnvChar **edited_environment(const Command *command, EnvChar **inherited, size_t inherited_count) {
    if (inherited_count >= SIZE_MAX / sizeof(EnvChar *) ||
        command->edit_count >= SIZE_MAX / sizeof(EnvChar *) - inherited_count) return NULL;
    EnvChar **entries = malloc((inherited_count + command->edit_count + 1) * sizeof(*entries));
    if (!entries) return NULL;
    size_t count = 0;
    for (size_t i = 0; i < inherited_count; ++i) {
        if (inherited_entry_kept(command, inherited[i])) entries[count++] = inherited[i];
    }
    for (size_t i = 0; i < command->edit_count; ++i) {
        if (!command->edits[i].remove) entries[count++] = command->edits[i].entry;
    }
    entries[count] = NULL;
    return entries;
}

#ifdef _WIN32
static int windows_environment(const Command *command, wchar_t **environment) {
    if (!command->env_cleared && !command->edit_count) return 0;
    wchar_t *block = command->env_cleared ? NULL : GetEnvironmentStringsW();
    if (!block && !command->env_cleared) return uv_translate_sys_error(GetLastError());
    size_t count = 0;
    for (wchar_t *entry = block; entry && *entry; entry += wcslen(entry) + 1) ++count;
    wchar_t **inherited = count ? malloc(count * sizeof(*inherited)) : NULL;
    int code = 0;
    if (count && !inherited) {
        code = UV_ENOMEM;
    } else {
        wchar_t *entry = block;
        for (size_t i = 0; i < count; ++i) {
            inherited[i] = entry;
            entry += wcslen(entry) + 1;
        }
        wchar_t **entries = edited_environment(command, inherited, count);
        if (!entries) {
            code = UV_ENOMEM;
        } else {
            size_t units = 1;
            count = 0;
            for (; entries[count]; ++count) {
                size_t length = wcslen(entries[count]) + 1;
                if (length > SIZE_MAX / sizeof(wchar_t) - units) { code = UV_ENOMEM; break; }
                units += length;
            }
            if (code == 0) {
                *environment = calloc(units > 1 ? units : 2, sizeof(wchar_t));
                if (!*environment) {
                    code = UV_ENOMEM;
                } else {
                    qsort(entries, count, sizeof(*entries), compare_env_entries);
                    entry = *environment;
                    for (size_t i = 0; i < count; ++i) {
                        size_t length = wcslen(entries[i]) + 1;
                        memcpy(entry, entries[i], length * sizeof(*entry));
                        entry += length;
                    }
                }
            }
            free(entries);
        }
    }
    free(inherited);
    if (block) FreeEnvironmentStringsW(block);
    return code;
}
#endif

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
#ifndef _WIN32
    // Keep pipe descriptors away from stdio, including when a parent stream is closed.
    for (int i = 0; i < 2; ++i) {
        if (ends[i] >= PROCESS_STREAMS) continue;
        int moved = fcntl(ends[i], F_DUPFD_CLOEXEC, PROCESS_STREAMS);
        if (moved < 0) {
            code = uv_translate_sys_error(errno);
            zstd_child_close_pipe(ends[0]);
            zstd_child_close_pipe(ends[1]);
            return code;
        }
        zstd_child_close_pipe(ends[i]);
        ends[i] = moved;
    }
#endif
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

#ifndef _WIN32
static int spawn_group(const Command *command, const int *modes, const int *fds,
                       char **environment, int32_t *child_pid) {
    posix_spawnattr_t attr;
    int code = posix_spawnattr_init(&attr);
    if (code != 0) return uv_translate_sys_error(code);
    posix_spawn_file_actions_t actions;
    code = posix_spawn_file_actions_init(&actions);
    if (code != 0) {
        posix_spawnattr_destroy(&attr);
        return uv_translate_sys_error(code);
    }

    sigset_t empty, defaults;
    sigemptyset(&empty);
    sigfillset(&defaults);
    sigdelset(&defaults, SIGKILL);
    sigdelset(&defaults, SIGSTOP);
    code = posix_spawnattr_setsigmask(&attr, &empty);
    if (code == 0) code = posix_spawnattr_setsigdefault(&attr, &defaults);
    if (code == 0) code = posix_spawnattr_setpgroup(&attr, 0);
    if (code == 0) {
        code = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    }
    if (code == 0 && command->cwd) {
        code = posix_spawn_file_actions_addchdir_np(&actions, command->cwd);
    }
    for (int i = 0; i < PROCESS_STREAMS && code == 0; ++i) {
        if (modes[i] == PROCESS_PIPE) code = posix_spawn_file_actions_adddup2(&actions, fds[i], i);
        if (modes[i] == PROCESS_NULL) {
            code = posix_spawn_file_actions_addopen(&actions, i, "/dev/null",
                                                    i == PROCESS_STDIN ? O_RDONLY : O_WRONLY, 0);
        }
    }
    if (code == 0) {
        pid_t pid;
        code = posix_spawnp(&pid, command->args[0], &actions, &attr, command->args, environment);
        if (code == 0) *child_pid = (int32_t)pid;
    }
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attr);
    return uv_translate_sys_error(code);
}

static ProcessStatus group_status(ChildProcess *child, int blocking) {
    if (!child->status.done) {
        siginfo_t info = {0};
        int result;
        // Retain the leader until close so its ID cannot be reused as a group ID.
        do {
            result = waitid(P_PID, child->pid, &info, WEXITED | WNOWAIT | (blocking ? 0 : WNOHANG));
        } while (result < 0 && errno == EINTR);
        if (result < 0) return (ProcessStatus){0, 0, 0, uv_translate_sys_error(errno)};
        if (info.si_pid) {
            child->status = info.si_code == CLD_EXITED ? (ProcessStatus){info.si_status, 0, 1, 0}
                                                      : (ProcessStatus){0, info.si_status, 1, 0};
        }
    }
    return child->status;
}
#endif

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
    child->grouped = command->grouped;
#ifdef _WIN32
    wchar_t *environment = NULL;
    if (code == 0) code = windows_environment(command, &environment);
    wchar_t *absolute_cwd = NULL;
    wchar_t *short_cwd = NULL;
    wchar_t *application = NULL;
    // Resolve the executable against the same child directory for either launch path.
    if (code == 0) code = zstd_windows_prepare_cwd(command->cwd, &absolute_cwd, &short_cwd);
    if (code == 0) {
        code = zstd_windows_application(command->args[0], absolute_cwd, environment, &application);
    }
    const wchar_t *launch_cwd = short_cwd ? short_cwd : absolute_cwd;
    // Serialize with libuv's Windows spawn, which can inherit handles from this process.
    AcquireSRWLockExclusive(&process_spawn_lock);
    if (code == 0 && (command->grouped || environment)) {
        code = zstd_windows_spawn(&child->windows, &child->pid, application, command->args,
                                  launch_cwd,
                                  environment, command->grouped, modes, child_fds);
    } else
#else
    char **environment = NULL;
    if (code == 0 && (command->env_cleared || command->edit_count)) {
        char **inherited = command->env_cleared ? NULL : host_environment();
        size_t count = 0;
        while (inherited && inherited[count]) ++count;
        environment = edited_environment(command, inherited, count);
        if (!environment) code = UV_ENOMEM;
    }
    if (code == 0 && command->grouped) {
        char *empty[] = {NULL};
        char **child_env = environment ? environment : host_environment();
        code = spawn_group(command, modes, child_fds, child_env ? child_env : empty, &child->pid);
    } else
#endif
    if (code == 0) {
        uv_process_options_t options = {0};
        options.args = command->args;
#ifdef _WIN32
        char *file = NULL;
        code = uv_utf16_to_wtf8((const uint16_t *)application, -1, &file, NULL);
        options.file = file;
        options.flags = UV_PROCESS_WINDOWS_FILE_PATH_EXACT_NAME;
        char *cwd = NULL;
        if (code == 0) code = uv_utf16_to_wtf8((const uint16_t *)launch_cwd, -1, &cwd, NULL);
        options.cwd = cwd;
#else
        options.file = command->args[0];
        options.env = environment;
        options.cwd = command->cwd;
#endif
        options.stdio = stdio;
        options.stdio_count = PROCESS_STREAMS;
        options.exit_cb = child_exited;
        if (code == 0) {
            code = uv_spawn(&child->loop, &child->process, &options);
            child->process.data = child;
            if (code == 0) child->pid = (int32_t)uv_process_get_pid(&child->process);
        }
#ifdef _WIN32
        free(file);
        free(cwd);
#endif
    }
#ifdef _WIN32
    ReleaseSRWLockExclusive(&process_spawn_lock);
    free(application);
    free(short_cwd);
    free(absolute_cwd);
#endif
    free(environment);
    for (int i = 0; i < PROCESS_STREAMS; ++i) zstd_child_close_pipe(child_fds[i]);
    if (code == 0) return (ProcessOwner){child, 0};
    for (int i = 0; i < PROCESS_STREAMS; ++i) zstd_child_close_pipe(child->fds[i]);
    uv_walk(&child->loop, close_spawn_handle, NULL);
    uv_run(&child->loop, UV_RUN_DEFAULT);
    uv_loop_close(&child->loop);
    free(child);
    return (ProcessOwner){NULL, code};
}

int32_t zstd_child_id(const ChildProcess *child) { return child->pid; }
ProcessStatus zstd_child_status(const ChildProcess *child) { return child->status; }

static ProcessStatus wait_child(ChildProcess *child, int blocking) {
#ifdef _WIN32
    if (child->windows.process) {
        if (!child->status.done) child->status = zstd_windows_wait(&child->windows, blocking);
        return child->status;
    }
#else
    if (child->grouped) return group_status(child, blocking);
#endif
    uv_run(&child->loop, blocking ? UV_RUN_DEFAULT : UV_RUN_NOWAIT);
    return child->status;
}

ProcessStatus zstd_child_try_wait(ChildProcess *child) { return wait_child(child, 0); }

int32_t zstd_child_take_pipe(ChildProcess *child, int32_t stream) {
    int fd = child->fds[stream];
    child->fds[stream] = NO_PROCESS_FD;
    return fd;
}

ProcessStatus zstd_child_wait(ChildProcess *child) {
    int code = zstd_child_close_pipe(zstd_child_take_pipe(child, PROCESS_STDIN));
    if (code != 0) return (ProcessStatus){0, 0, 0, code};
    return wait_child(child, 1);
}

int32_t zstd_child_kill(ChildProcess *child) {
    ProcessStatus status = zstd_child_try_wait(child);
    if (status.done || status.code) return status.code;
#ifdef _WIN32
    if (child->windows.process) return zstd_windows_kill(&child->windows, 0);
#else
    if (child->grouped) {
        if (kill(child->pid, SIGKILL) == 0 || errno == ESRCH) return 0;
        return uv_translate_sys_error(errno);
    }
#endif
    return uv_process_kill(&child->process, SIGKILL);
}

int32_t zstd_child_kill_group(ChildProcess *child) {
    if (!child->grouped) return ZSTD_SUBPROCESS_INVALID_ARGUMENT;
#ifdef _WIN32
    return zstd_windows_kill(&child->windows, 1);
#else
    ProcessStatus status = group_status(child, 0);
    if (status.code != 0) return status.code;
    if (kill(-child->pid, SIGKILL) == 0 || errno == ESRCH) return 0;
    return uv_translate_sys_error(errno);
#endif
}

ProcessStatus zstd_child_close(ChildProcess *child) {
    int code = 0;
    for (int i = 0; i < PROCESS_STREAMS; ++i) {
        int closed = zstd_child_close_pipe(child->fds[i]);
        if (code == 0) code = closed;
    }
    ProcessStatus status = wait_child(child, 1);
#ifdef _WIN32
    zstd_windows_close(&child->windows);
#else
    if (child->grouped) {
        pid_t reaped;
        do {
            reaped = waitpid(child->pid, NULL, 0);
        } while (reaped < 0 && errno == EINTR);
        if (reaped < 0 && status.code == 0) status.code = uv_translate_sys_error(errno);
    }
#endif
    int loop_closed = uv_loop_close(&child->loop);
    if (status.code == 0) status.code = code != 0 ? code : loop_closed;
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

ProcessPoll zstd_child_try_read(int32_t fd, uint8_t *target, uintptr_t length) {
    // Only the owning reader can consume bytes between readiness and read.
#ifdef _WIN32
    DWORD available;
    HANDLE handle = uv_get_osfhandle(fd);
    if (!PeekNamedPipe(handle, NULL, 0, NULL, &available, NULL)) {
        DWORD code = GetLastError();
        if (code == ERROR_BROKEN_PIPE || code == ERROR_HANDLE_EOF) return (ProcessPoll){0, PIPE_EOF, 0};
        return (ProcessPoll){0, PIPE_IDLE, uv_translate_sys_error(code)};
    }
    if (available == 0) return (ProcessPoll){0, PIPE_IDLE, 0};
    if (length > available) length = available;
#else
    struct pollfd watched = {fd, POLLIN, 0};
    int ready;
    do {
        ready = poll(&watched, 1, 0);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0) return (ProcessPoll){0, PIPE_IDLE, uv_translate_sys_error(errno)};
    if (ready == 0) return (ProcessPoll){0, PIPE_IDLE, 0};
#endif
    ProcessTransfer result = zstd_child_read(fd, target, length);
    return (ProcessPoll){result.count, result.count == 0 ? PIPE_EOF : PIPE_DATA, result.code};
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
