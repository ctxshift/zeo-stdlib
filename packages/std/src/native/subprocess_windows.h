#ifndef ZSTD_SUBPROCESS_WINDOWS_H
#define ZSTD_SUBPROCESS_WINDOWS_H

enum { PROCESS_STDIN, PROCESS_STDOUT, PROCESS_STDERR, PROCESS_STREAMS };
enum { PROCESS_INHERIT, PROCESS_NULL, PROCESS_PIPE };

typedef struct {
    HANDLE process;
    HANDLE job;
    int killed;
} WindowsChild;

int zstd_windows_widen(const char *text, wchar_t **wide);
int zstd_windows_prepare_cwd(const char *cwd, wchar_t **absolute, wchar_t **short_cwd);
int zstd_windows_application(const char *program, const wchar_t *cwd, const wchar_t *environment,
                             wchar_t **application);
int zstd_windows_spawn(WindowsChild *child, int32_t *pid, const wchar_t *application,
                       char *const *args, const wchar_t *cwd,
                       wchar_t *environment, int grouped, const int *modes, const int *fds);
ProcessStatus zstd_windows_wait(const WindowsChild *child, int blocking);
int zstd_windows_kill(WindowsChild *child, int group);
void zstd_windows_close(WindowsChild *child);

#endif
