#define _GNU_SOURCE
#include "uv.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <wchar.h>
#pragma comment(lib, "shell32.lib")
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
static ProcessRead copy_wide(const wchar_t *source, uint8_t *target, uintptr_t capacity) {
    size_t length = wcslen(source);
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

ProcessRead zstd_process_arg_count(void) {
    int count = 0;
    wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) return failure((int32_t)GetLastError());
    LocalFree(arguments);
    return ok((uintptr_t)count);
}

ProcessRead zstd_process_arg(uintptr_t index, uint8_t *target, uintptr_t capacity) {
    int count = 0;
    wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) return failure((int32_t)GetLastError());
    ProcessRead result = index < (uintptr_t)count
        ? copy_wide(arguments[index], target, capacity) : absent();
    LocalFree(arguments);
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
    return uv_available_parallelism();
}
