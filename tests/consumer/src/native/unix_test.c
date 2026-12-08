#ifndef _WIN32
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int32_t zstd_test_unix_nonblocking(int32_t fd) {
    int flags = fcntl(fd, F_GETFL);
    return flags < 0 ? -1 : (flags & O_NONBLOCK) != 0;
}

uintptr_t zstd_test_unix_mode_fixture(uint8_t *path, uintptr_t capacity) {
    char name[] = "/tmp/zeo-mode-XXXXXX";
    if (capacity < sizeof(name)) return 0;
    int fd = mkstemp(name);
    if (fd < 0) return 0;
    if (close(fd) != 0) { unlink(name); return 0; }
    memcpy(path, name, sizeof(name));
    return sizeof(name) - 1;
}

int32_t zstd_test_unix_mode(const uint8_t *path) {
    struct stat info;
    if (stat((const char *)path, &info) != 0) return -1;
    return (int32_t)(info.st_mode & 07777);
}

int32_t zstd_test_unix_file(void) {
    char path[] = "zeo-mapping-XXXXXX";
    const char data[] = "mapped bytes";
    int fd = mkstemp(path);
    if (fd < 0) return -1;
    if (unlink(path) != 0 || write(fd, data, sizeof(data) - 1) != sizeof(data) - 1) {
        close(fd);
        return -1;
    }
    return fd;
}

int32_t zstd_test_unix_close(int32_t fd) { return close(fd); }

uintptr_t zstd_test_unix_socket_path(uint8_t *path, uintptr_t capacity) {
    char directory[] = "/tmp/zeo-unix-XXXXXX";
    const char suffix[] = "/socket";
    /* Include the terminator from the suffix only. */
    size_t required = sizeof(directory) - 1 + sizeof(suffix);
    if (capacity < required || !mkdtemp(directory)) return 0;
    memcpy(path, directory, sizeof(directory) - 1);
    memcpy(path + sizeof(directory) - 1, suffix, sizeof(suffix));
    return required - 1;
}

void zstd_test_unix_remove_socket(uint8_t *path) {
    char *name = (char *)path;
    unlink(name);
    *strrchr(name, '/') = '\0';
    rmdir(name);
}

#if defined(__linux__) || defined(__APPLE__)
#include <sys/socket.h>

/* Send one descriptor over the library cap to exercise receiver cleanup. */
int32_t zstd_test_unix_send_excess(int32_t socket, int32_t fd, uintptr_t count) {
    int *fds = malloc(count * sizeof(int));
    size_t size = CMSG_SPACE(count * sizeof(int));
    void *control = calloc(1, size);
    ssize_t sent = -1;
    if (fds && control) {
        for (uintptr_t i = 0; i < count; ++i) fds[i] = fd;
        char byte = 'x';
        struct iovec payload = {.iov_base = &byte, .iov_len = sizeof(byte)};
        struct msghdr message = {
            .msg_iov = &payload, .msg_iovlen = 1,
            .msg_control = control, .msg_controllen = size,
        };
        struct cmsghdr *header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(count * sizeof(int));
        memcpy(CMSG_DATA(header), fds, count * sizeof(int));
        sent = sendmsg(socket, &message, 0);
    }
    free(control);
    free(fds);
    return sent == 1 ? 0 : -1;
}
#endif
#ifdef __linux__
#include <dirent.h>
#include <errno.h>
#if !defined(SO_PASSPIDFD) && (defined(__x86_64__) || defined(__aarch64__) || \
    defined(__i386__) || defined(__arm__) || defined(__riscv))
#define SO_PASSPIDFD 76
#endif

/* Enable Linux SO_PASSPIDFD on a socket; return 0 enabled, 1 unsupported, -1 error. */
int32_t zstd_test_unix_enable_passpidfd(int32_t fd) {
#ifdef SO_PASSPIDFD
    int enabled = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_PASSPIDFD, &enabled, sizeof(enabled)) == 0) return 0;
    if (errno == ENOPROTOOPT || errno == EINVAL) return 1;
    return -1;
#else
    (void)fd;
    return 1;
#endif
}

/* Count open file descriptors in /proc/self/fd excluding the directory handle itself. */
int32_t zstd_test_unix_count_open_fds(void) {
    DIR *dir = opendir("/proc/self/fd");
    if (!dir) return -1;
    int self_fd = dirfd(dir);
    int32_t count = 0;
    for (struct dirent *entry = readdir(dir); entry; entry = readdir(dir)) {
        if (entry->d_name[0] == '.') continue;
        char *end = NULL;
        long value = strtol(entry->d_name, &end, 10);
        if (end && *end == '\0' && value != (long)self_fd) ++count;
    }
    closedir(dir);
    return count;
}
#endif
#else
#include <stdint.h>

int32_t zstd_test_unix_close(int32_t fd) { (void)fd; return -1; }
#endif
