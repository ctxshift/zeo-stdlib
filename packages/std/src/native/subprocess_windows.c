#include "subprocess.h"
#ifdef _WIN32
#include "uv.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "subprocess_windows.h"

static int windows_error(void) { return uv_translate_sys_error(GetLastError()); }

int zstd_windows_widen(const char *text, wchar_t **wide) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!length) return windows_error();
    wchar_t *result = malloc((size_t)length * sizeof(*result));
    if (!result) return UV_ENOMEM;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, result, length)) {
        int code = windows_error();
        free(result);
        return code;
    }
    *wide = result;
    return 0;
}

static int absolute_path(const wchar_t *path, wchar_t **absolute) {
    DWORD capacity = GetFullPathNameW(path, 0, NULL, NULL);
    if (!capacity) return windows_error();
    wchar_t *result = malloc((size_t)capacity * sizeof(*result));
    if (!result) return UV_ENOMEM;
    DWORD length = GetFullPathNameW(path, capacity, result, NULL);
    if (length == 0 || length >= capacity) {
        int code = length == 0 ? windows_error() : UV_ENOBUFS;
        free(result);
        return code;
    }
    *absolute = result;
    return 0;
}

static int path_separator(wchar_t character) {
    return character == L'\\' || character == L'/';
}

typedef enum { PATH_RELATIVE, PATH_ROOTED, PATH_DRIVE_RELATIVE, PATH_ABSOLUTE } PathKind;

typedef struct {
    PathKind kind;
    size_t length;
    wchar_t drive;
    int verbatim;
} PathRoot;

static int drive_letter(wchar_t character) {
    return (character >= L'A' && character <= L'Z') || (character >= L'a' && character <= L'z');
}

static size_t component_end(const wchar_t *path, size_t start, size_t length) {
    while (start < length && !path_separator(path[start])) ++start;
    return start;
}

static size_t share_end(const wchar_t *path, size_t server, size_t length) {
    size_t separator = component_end(path, server, length);
    if (separator == server || separator == length) return 0;
    size_t share = separator + 1;
    size_t end = component_end(path, share, length);
    return end == share ? 0 : end;
}

static PathRoot path_root(const wchar_t *path, size_t length) {
    if (length >= 2 && path_separator(path[0]) && path_separator(path[1])) {
        if (length >= 4 && (path[2] == L'?' || path[2] == L'.') && path_separator(path[3])) {
            if (length >= 7 && drive_letter(path[4]) && path[5] == L':' && path_separator(path[6])) {
                return (PathRoot){PATH_ABSOLUTE, 6, path[4], 1};
            }
            if (length >= 8 && _wcsnicmp(path + 4, L"UNC\\", 4) == 0) {
                return (PathRoot){PATH_ABSOLUTE, share_end(path, 8, length), 0, 1};
            }
            // A device or volume GUID has a single root component after the prefix.
            size_t end = component_end(path, 4, length);
            return (PathRoot){PATH_ABSOLUTE, end == 4 ? 0 : end, 0, 1};
        }
        return (PathRoot){PATH_ABSOLUTE, share_end(path, 2, length), 0, 0};
    }
    if (length && path_separator(path[0])) return (PathRoot){PATH_ROOTED, 1, 0, 0};
    if (length >= 2 && drive_letter(path[0]) && path[1] == L':') {
        PathKind kind = length >= 3 && path_separator(path[2]) ? PATH_ABSOLUTE : PATH_DRIVE_RELATIVE;
        return (PathRoot){kind, 2, path[0], 0};
    }
    return (PathRoot){PATH_RELATIVE, 0, 0, 0};
}

static int extended_absolute_path(const wchar_t *path, wchar_t **absolute) {
    // GetFullPathNameW can trim dots even from a verbatim path.
    if (path_root(path, wcslen(path)).verbatim) {
        *absolute = _wcsdup(path);
        return *absolute ? 0 : UV_ENOMEM;
    }
    wchar_t *result = NULL;
    int code = absolute_path(path, &result);
    if (code != 0) return code;
    size_t length = wcslen(result);
    PathRoot root = path_root(result, length);
    if (length >= MAX_PATH && root.kind == PATH_ABSOLUTE && root.length && !root.verbatim) {
        const wchar_t *prefix = root.drive ? L"\\\\?\\" : L"\\\\?\\UNC\\";
        size_t prefix_length = wcslen(prefix);
        size_t skip = root.drive ? 0 : 2;
        wchar_t *extended = malloc((prefix_length + length - skip + 1) * sizeof(*extended));
        if (!extended) { free(result); return UV_ENOMEM; }
        memcpy(extended, prefix, prefix_length * sizeof(*extended));
        memcpy(extended + prefix_length, result + skip, (length - skip + 1) * sizeof(*extended));
        free(result);
        result = extended;
    }
    *absolute = result;
    return 0;
}

static int current_directory(wchar_t **cwd) {
    DWORD capacity = GetCurrentDirectoryW(0, NULL);
    if (!capacity) return windows_error();
    wchar_t *result = malloc((size_t)capacity * sizeof(*result));
    if (!result) return UV_ENOMEM;
    DWORD length = GetCurrentDirectoryW(capacity, result);
    if (!length || length >= capacity) {
        int code = length == 0 ? windows_error() : UV_ENOBUFS;
        free(result);
        return code;
    }
    *cwd = result;
    return 0;
}

static int validate_launch_cwd(const wchar_t *cwd) {
    size_t length = wcslen(cwd);
    PathRoot root = path_root(cwd, length);
    if (!root.verbatim) return 0;

    // CreateProcessW normalizes the cwd even when it opens the image verbatim.
    while (length > root.length && path_separator(cwd[length - 1])) --length;
    if (!root.length || cwd[length - 1] == L'.' || cwd[length - 1] == L' ') {
        return ZSTD_SUBPROCESS_UNSUPPORTED;
    }
    wchar_t *normalized = NULL;
    int code = absolute_path(cwd, &normalized);
    if (code == 0 && wcscmp(cwd, normalized) != 0) code = ZSTD_SUBPROCESS_UNSUPPORTED;
    free(normalized);
    return code;
}

static int short_launch_cwd(const wchar_t *cwd, wchar_t **short_cwd) {
    if (wcslen(cwd) < MAX_PATH - 1) return 0;
    wchar_t buffer[MAX_PATH];
    DWORD length = GetShortPathNameW(cwd, buffer, MAX_PATH);
    if (!length || length >= MAX_PATH - 1) return 0;
    wchar_t *result = malloc((length + 1) * sizeof(*result));
    if (!result) return UV_ENOMEM;
    memcpy(result, buffer, (length + 1) * sizeof(*result));
    *short_cwd = result;
    return 0;
}

int zstd_windows_prepare_cwd(const char *cwd, wchar_t **absolute, wchar_t **short_cwd) {
    wchar_t *wide = NULL;
    int code = cwd ? zstd_windows_widen(cwd, &wide) : current_directory(&wide);
    if (code == 0) code = extended_absolute_path(wide, absolute);
    free(wide);
    if (code == 0) code = validate_launch_cwd(*absolute);
    // CreateProcessW can require a short alias for a long working directory.
    if (code == 0) code = short_launch_cwd(*absolute, short_cwd);
    if (code == 0 && *short_cwd) code = validate_launch_cwd(*short_cwd);
    return code;
}

static int is_file(const wchar_t *path) {
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static wchar_t *join_verbatim_directory(wchar_t *out, const wchar_t *root,
                                       const wchar_t *directory, size_t length) {
    // Win32 leaves verbatim paths untouched. Normalize only the appended relative components.
    size_t start = 0;
    while (start < length) {
        if (path_separator(directory[start])) { ++start; continue; }
        size_t end = component_end(directory, start, length);
        size_t count = end - start;
        if (count == 2 && directory[start] == L'.' && directory[start + 1] == L'.') {
            while (out > root && path_separator(out[-1])) --out;
            while (out > root && !path_separator(out[-1])) --out;
        } else if (count != 1 || directory[start] != L'.') {
            if (!path_separator(out[-1])) *out++ = L'\\';
            memcpy(out, directory + start, count * sizeof(*out));
            out += count;
        }
        start = end;
    }
    if (!path_separator(out[-1])) *out++ = L'\\';
    return out;
}

static int candidate_path(const wchar_t *cwd, const wchar_t *directory, size_t dir_length,
                          const wchar_t *name, wchar_t **path, wchar_t **name_end) {
    size_t cwd_length = wcslen(cwd);
    PathRoot base = path_root(cwd, cwd_length);
    PathRoot dir = path_root(directory, dir_length);
    if (dir.kind == PATH_ABSOLUTE) {
        cwd_length = 0;
    } else if (dir.kind == PATH_ROOTED) {
        if (!base.length) return UV_ENOENT;
        cwd_length = base.length;
    } else if (dir.kind == PATH_DRIVE_RELATIVE) {
        if (base.drive && CompareStringOrdinal(&base.drive, 1, &dir.drive, 1, TRUE) == CSTR_EQUAL) {
            directory += dir.length;
            dir_length -= dir.length;
        } else {
            cwd_length = 0;
        }
    }

    size_t name_length = wcslen(name);
    wchar_t *candidate = malloc((cwd_length + dir_length + name_length + 7) * sizeof(*candidate));
    if (!candidate) return UV_ENOMEM;
    wchar_t *out = candidate;
    if (cwd_length && base.verbatim && base.length) {
        memcpy(out, cwd, cwd_length * sizeof(*out));
        out = join_verbatim_directory(out + cwd_length, candidate + base.length, directory, dir_length);
    } else {
        memcpy(out, cwd, cwd_length * sizeof(*out));
        out += cwd_length;
        if (cwd_length && !path_separator(out[-1]) && out[-1] != L':' &&
            !(dir_length && path_separator(directory[0]))) *out++ = L'\\';
        memcpy(out, directory, dir_length * sizeof(*out));
        out += dir_length;
        if (dir_length && !path_separator(out[-1]) && out[-1] != L':') *out++ = L'\\';
    }
    memcpy(out, name, (name_length + 1) * sizeof(*out));
    *path = candidate;
    *name_end = out + name_length;
    return 0;
}

static int probe_application(const wchar_t *candidate, wchar_t **application) {
    wchar_t *absolute = NULL;
    int code = extended_absolute_path(candidate, &absolute);
    if (code != 0) return code;
    if (!is_file(absolute)) {
        free(absolute);
        return UV_ENOENT;
    }
    *application = absolute;
    return 0;
}

static int find_in_directory(const wchar_t *cwd, const wchar_t *directory, size_t dir_length,
                             const wchar_t *name, wchar_t **application) {
    wchar_t *candidate, *name_end;
    int code = candidate_path(cwd, directory, dir_length, name, &candidate, &name_end);
    if (code != 0) return code;
    const wchar_t *dot = wcschr(name, L'.');
    code = dot && dot[1] ? probe_application(candidate, application) : UV_ENOENT;
    if (code == UV_ENOENT) {
        // The default libuv spawn tries .com before .exe, independently of PATHEXT.
        if (name_end[-1] != L'.') *name_end++ = L'.';
        wcscpy(name_end, L"com");
        code = probe_application(candidate, application);
        if (code == UV_ENOENT) {
            wcscpy(name_end, L"exe");
            code = probe_application(candidate, application);
        }
    }
    free(candidate);
    return code;
}

static const wchar_t *environment_path(const wchar_t *environment) {
    for (const wchar_t *entry = environment; *entry; entry += wcslen(entry) + 1) {
        if (_wcsnicmp(entry, L"PATH=", 5) == 0) return entry + 5;
    }
    return L"";
}

static int inherited_path(wchar_t **path) {
    SetLastError(ERROR_SUCCESS);
    DWORD capacity = GetEnvironmentVariableW(L"PATH", NULL, 0);
    if (!capacity) {
        DWORD code = GetLastError();
        return code == ERROR_ENVVAR_NOT_FOUND ? 0 : uv_translate_sys_error(code);
    }
    wchar_t *result = malloc((size_t)capacity * sizeof(*result));
    if (!result) return UV_ENOMEM;
    SetLastError(ERROR_SUCCESS);
    DWORD length = GetEnvironmentVariableW(L"PATH", result, capacity);
    if (length >= capacity || (length == 0 && GetLastError() != ERROR_SUCCESS)) {
        int code = length >= capacity ? UV_ENOBUFS : windows_error();
        free(result);
        return code;
    }
    result[length] = 0;
    *path = result;
    return 0;
}

static int search_path(const wchar_t *cwd, const wchar_t *path, const wchar_t *name, wchar_t **application) {
    while (path && *path) {
        if (*path == L';') {
            ++path;
            continue;
        }
        const wchar_t *end = path;
        if (*path == L'"' || *path == L'\'') {
            end = wcschr(path + 1, *path);
            if (!end) end = path + wcslen(path);
        }
        end += wcscspn(end, L";");
        const wchar_t *directory = path;
        size_t length = (size_t)(end - path);
        if (*directory == L'"' || *directory == L'\'') { ++directory; --length; }
        if (length && (directory[length - 1] == L'"' || directory[length - 1] == L'\'')) --length;
        if (length) {
            int code = find_in_directory(cwd, directory, length, name, application);
            if (code != UV_ENOENT) return code;
        }
        path = end;
    }
    return UV_ENOENT;
}

static int resolve_application(const wchar_t *file, const wchar_t *cwd, const wchar_t *environment,
                               wchar_t **application) {
    const wchar_t *name = file;
    for (const wchar_t *p = file; *p; ++p) {
        if (path_separator(*p) || *p == L':') name = p + 1;
    }
    if (!*name || wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0) return UV_ENOENT;
    if (name != file) return find_in_directory(cwd, file, (size_t)(name - file), name, application);

    if (NeedCurrentDirectoryForExePathW(L"")) {
        int code = find_in_directory(cwd, L"", 0, name, application);
        if (code != UV_ENOENT) return code;
    }
    if (environment) return search_path(cwd, environment_path(environment), name, application);

    wchar_t *path = NULL;
    int code = inherited_path(&path);
    if (code == 0) code = search_path(cwd, path, name, application);
    free(path);
    return code;
}

int zstd_windows_application(const char *program, const wchar_t *cwd, const wchar_t *environment,
                             wchar_t **application) {
    wchar_t *file = NULL;
    int code = zstd_windows_widen(program, &file);
    if (code == 0) code = resolve_application(file, cwd, environment, application);
    free(file);
    return code;
}

enum { COMMAND_LINE_CAPACITY = 32767 };

static int append_argument(wchar_t **cursor, wchar_t *end, const wchar_t *arg, int first) {
    wchar_t *out = *cursor;
    if (end - out < 3) return UV_E2BIG;
    if (!first) *out++ = L' ';
    *out++ = L'"';
    // argv[0] uses the executable-name parser. Other arguments use CRT quoting.
    for (;;) {
        size_t slashes = 0;
        while (*arg == L'\\') { ++slashes; ++arg; }
        if (first && *arg == L'"') return UV_EINVAL;
        if (!first && (*arg == L'"' || *arg == 0)) slashes = 2 * slashes + (*arg == L'"');
        if (slashes >= (size_t)(end - out)) return UV_E2BIG;
        while (slashes-- != 0) *out++ = L'\\';
        if (!*arg) break;
        *out++ = *arg++;
    }
    *out++ = L'"';
    *cursor = out;
    return 0;
}

static int command_line(char *const *args, wchar_t *line) {
    wchar_t *out = line;
    wchar_t *end = line + COMMAND_LINE_CAPACITY - 1;
    for (size_t i = 0; args[i]; ++i) {
        wchar_t *arg;
        int code = zstd_windows_widen(args[i], &arg);
        if (code != 0) return code;
        code = append_argument(&out, end, arg, i == 0);
        free(arg);
        if (code != 0) return code;
    }
    *out = 0;
    return 0;
}

static int stdio_handle(int stream, int mode, int fd, HANDLE *handle) {
    const DWORD handles[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
    HANDLE source = mode == PROCESS_PIPE ? uv_get_osfhandle(fd) : GetStdHandle(handles[stream]);
    if (mode == PROCESS_NULL || (mode == PROCESS_INHERIT && (!source || source == INVALID_HANDLE_VALUE))) {
        SECURITY_ATTRIBUTES security = {sizeof(security), NULL, TRUE};
        DWORD access = stream == PROCESS_STDIN ? GENERIC_READ : GENERIC_WRITE;
        HANDLE null = CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &security, OPEN_EXISTING, 0, NULL);
        if (null == INVALID_HANDLE_VALUE) return windows_error();
        *handle = null;
        return 0;
    }
    HANDLE self = GetCurrentProcess();
    return DuplicateHandle(self, source, self, handle, 0, TRUE, DUPLICATE_SAME_ACCESS) ? 0 : windows_error();
}

static int start_process(const wchar_t *application, wchar_t *line, const wchar_t *cwd,
                         wchar_t *environment, const HANDLE *handles, HANDLE job,
                         PROCESS_INFORMATION *process) {
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
    if (!bytes) return windows_error();
    STARTUPINFOEXW startup = {0};
    startup.lpAttributeList = malloc(bytes);
    if (!startup.lpAttributeList) return UV_ENOMEM;
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) {
        int code = windows_error();
        free(startup.lpAttributeList);
        return code;
    }
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = handles[PROCESS_STDIN];
    startup.StartupInfo.hStdOutput = handles[PROCESS_STDOUT];
    startup.StartupInfo.hStdError = handles[PROCESS_STDERR];
    int code = 0;
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   (void *)handles, PROCESS_STREAMS * sizeof(*handles), NULL, NULL)) {
        code = windows_error();
    } else {
        DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
        if (job) flags |= CREATE_SUSPENDED;
        if (!CreateProcessW(application, line, NULL, NULL, TRUE, flags, environment, cwd,
                            &startup.StartupInfo, process)) {
            code = windows_error();
        }
    }
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    free(startup.lpAttributeList);
    return code;
}

int zstd_windows_spawn(WindowsChild *child, int32_t *pid, const wchar_t *application,
                       char *const *args, const wchar_t *cwd,
                       wchar_t *environment, int grouped, const int *modes, const int *fds) {
    wchar_t *line = malloc(COMMAND_LINE_CAPACITY * sizeof(*line));
    if (!line) return UV_ENOMEM;
    int code = command_line(args, line);
    HANDLE handles[PROCESS_STREAMS] = {0};
    for (int i = 0; i < PROCESS_STREAMS && code == 0; ++i) code = stdio_handle(i, modes[i], fds[i], &handles[i]);
    HANDLE job = NULL;
    if (code == 0 && grouped) {
        job = CreateJobObjectW(NULL, NULL);
        if (!job) code = windows_error();
    }
    PROCESS_INFORMATION process = {0};
    if (code == 0) code = start_process(application, line, cwd, environment, handles, job, &process);
    if (code == 0 && job) {
        // The child cannot spawn descendants before it is assigned to the job.
        if (!AssignProcessToJobObject(job, process.hProcess) || ResumeThread(process.hThread) == (DWORD)-1) {
            code = windows_error();
            if (TerminateProcess(process.hProcess, 1)) WaitForSingleObject(process.hProcess, INFINITE);
        }
    }
    for (int i = 0; i < PROCESS_STREAMS; ++i) if (handles[i]) CloseHandle(handles[i]);
    free(line);
    if (process.hThread) CloseHandle(process.hThread);
    if (code != 0) {
        if (process.hProcess) CloseHandle(process.hProcess);
        if (job) CloseHandle(job);
        return code;
    }
    child->process = process.hProcess;
    child->job = job;
    *pid = (int32_t)process.dwProcessId;
    return 0;
}

ProcessStatus zstd_windows_wait(const WindowsChild *child, int blocking) {
    DWORD wait = WaitForSingleObject(child->process, blocking ? INFINITE : 0);
    if (wait == WAIT_TIMEOUT) return (ProcessStatus){0, 0, 0, 0};
    DWORD exit_code;
    if (wait != WAIT_OBJECT_0 || !GetExitCodeProcess(child->process, &exit_code))
        return (ProcessStatus){0, 0, 0, windows_error()};
    return (ProcessStatus){exit_code, child->killed ? SIGKILL : 0, 1, 0};
}

int zstd_windows_kill(WindowsChild *child, int group) {
    int running = WaitForSingleObject(child->process, 0) == WAIT_TIMEOUT;
    BOOL terminated = group ? TerminateJobObject(child->job, 1) : TerminateProcess(child->process, 1);
    if (terminated) {
        if (running) child->killed = 1;
        return 0;
    }
    int code = windows_error();
    if (!group && WaitForSingleObject(child->process, 0) == WAIT_OBJECT_0) return 0;
    return code;
}

void zstd_windows_close(WindowsChild *child) {
    if (child->process) CloseHandle(child->process);
    if (child->job) CloseHandle(child->job);
}
#endif
