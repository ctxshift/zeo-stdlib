#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#elif defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif

#include <stddef.h>
#include <stdint.h>

/* Shims return a positive errno or a negative portable status. */
enum {
    ZUNIX_UNSUPPORTED = -1,
    ZUNIX_INVALID_PATH = -2,
    ZUNIX_TRUNCATED_CONTROL = -3,
};

typedef struct { int32_t fd, code; } UnixFd;
typedef struct { int32_t first, second, code; } UnixPair;
typedef struct { uintptr_t count; int32_t code; } UnixIo;
typedef struct { uint8_t *address; int32_t code; } UnixMap;
typedef struct { int32_t value, code; } UnixIoctl;
typedef struct { int32_t fd; uint32_t interests, events; } UnixPollFd;
typedef struct { uintptr_t bytes, fds; int32_t code; } UnixMessage;

#if defined(_WIN32) || defined(__wasi__)

UnixFd zstd_unix_dup(int32_t fd) { (void)fd; return (UnixFd){0, ZUNIX_UNSUPPORTED}; }
int32_t zstd_unix_close(int32_t fd) { (void)fd; return ZUNIX_UNSUPPORTED; }
int32_t zstd_unix_check_cloexec(int32_t fd) { (void)fd; return ZUNIX_UNSUPPORTED; }
int32_t zstd_unix_set_nonblocking(int32_t fd, int32_t enabled) {
    (void)fd; (void)enabled; return ZUNIX_UNSUPPORTED;
}
int32_t zstd_unix_chmod(const uint8_t *path, uintptr_t length, uint32_t permissions) {
    (void)path; (void)length; (void)permissions; return ZUNIX_UNSUPPORTED;
}
UnixFd zstd_unix_memfd(const uint8_t *label, uintptr_t length, int64_t size) {
    (void)label; (void)length; (void)size; return (UnixFd){0, ZUNIX_UNSUPPORTED};
}
UnixPair zstd_unix_pipe(void) { return (UnixPair){0, 0, ZUNIX_UNSUPPORTED}; }
UnixIo zstd_unix_read(int32_t fd, uint8_t *target, uintptr_t length) {
    (void)fd; (void)target; (void)length;
    return (UnixIo){0, ZUNIX_UNSUPPORTED};
}
UnixIo zstd_unix_write(int32_t fd, uint8_t *source, uintptr_t length) {
    (void)fd; (void)source; (void)length;
    return (UnixIo){0, ZUNIX_UNSUPPORTED};
}
UnixIo zstd_unix_poll(uint8_t *raw_entries, uintptr_t count, int32_t timeout) {
    (void)raw_entries; (void)count; (void)timeout;
    return (UnixIo){0, ZUNIX_UNSUPPORTED};
}
UnixMap zstd_unix_map_anonymous(uintptr_t length, uint32_t prot, uint32_t visibility) {
    (void)length; (void)prot; (void)visibility;
    return (UnixMap){NULL, ZUNIX_UNSUPPORTED};
}
UnixMap zstd_unix_map_fd(int32_t fd, uintptr_t length, uint64_t offset,
                        uint32_t prot, uint32_t visibility) {
    (void)fd; (void)length; (void)offset; (void)prot; (void)visibility;
    return (UnixMap){NULL, ZUNIX_UNSUPPORTED};
}
int32_t zstd_unix_unmap(uint8_t *address, uintptr_t length) {
    (void)address; (void)length;
    return ZUNIX_UNSUPPORTED;
}
uintptr_t zstd_unix_fionread(void) { return 0; }
UnixIoctl ioctl_ptr(int32_t fd, uintptr_t request, uint8_t *arg) {
    (void)fd; (void)request; (void)arg;
    return (UnixIoctl){0, ZUNIX_UNSUPPORTED};
}
UnixIoctl ioctl_int(int32_t fd, uintptr_t request, int32_t arg) {
    (void)fd; (void)request; (void)arg;
    return (UnixIoctl){0, ZUNIX_UNSUPPORTED};
}
UnixFd zstd_unix_bind(uint8_t *path, uintptr_t length, int32_t backlog) {
    (void)path; (void)length; (void)backlog;
    return (UnixFd){0, ZUNIX_UNSUPPORTED};
}
UnixFd zstd_unix_connect(uint8_t *path, uintptr_t length) {
    (void)path; (void)length;
    return (UnixFd){0, ZUNIX_UNSUPPORTED};
}
UnixFd zstd_unix_accept(int32_t fd) { (void)fd; return (UnixFd){0, ZUNIX_UNSUPPORTED}; }
UnixPair zstd_unix_socketpair(void) { return (UnixPair){0, 0, ZUNIX_UNSUPPORTED}; }
UnixIo zstd_unix_send(int32_t fd, uint8_t *source, uintptr_t length,
                      uint8_t *fds, uintptr_t count) {
    (void)fd; (void)source; (void)length; (void)fds; (void)count;
    return (UnixIo){0, ZUNIX_UNSUPPORTED};
}
UnixMessage zstd_unix_recv(int32_t fd, uint8_t *target, uintptr_t length,
                           uint8_t *fds, uintptr_t capacity) {
    (void)fd; (void)target; (void)length; (void)fds; (void)capacity;
    return (UnixMessage){0, 0, ZUNIX_UNSUPPORTED};
}

#else

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static char *terminated_name(const uint8_t *bytes, uintptr_t length) {
    if (length == SIZE_MAX) return NULL;
    char *name = malloc((size_t)length + 1);
    if (!name) return NULL;
    if (length != 0) memcpy(name, bytes, (size_t)length);
    name[length] = 0;
    return name;
}

int32_t zstd_unix_set_nonblocking(int32_t fd, int32_t enabled) {
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0) return errno;
    int desired = enabled ? flags | O_NONBLOCK : flags & ~O_NONBLOCK;
    if (desired == flags) return 0;
    return fcntl(fd, F_SETFL, desired) == 0 ? 0 : errno;
}

int32_t zstd_unix_chmod(const uint8_t *path, uintptr_t length, uint32_t permissions) {
    char *name = terminated_name(path, length);
    if (!name) return ENOMEM;
    int code = chmod(name, (mode_t)permissions) == 0 ? 0 : errno;
    free(name);
    return code;
}

UnixFd zstd_unix_memfd(const uint8_t *label, uintptr_t length, int64_t size) {
#ifdef __linux__
    char *name = terminated_name(label, length);
    if (!name) return (UnixFd){0, ENOMEM};
    int fd = memfd_create(name, MFD_CLOEXEC);
    int code = fd < 0 ? errno : 0;
    free(name);
    if (fd < 0) return (UnixFd){0, code == ENOSYS ? ZUNIX_UNSUPPORTED : code};
    if (ftruncate(fd, (off_t)size) != 0) {
        code = errno;
        close(fd);
        return (UnixFd){0, code};
    }
    return (UnixFd){fd, 0};
#else
    (void)label; (void)length; (void)size;
    return (UnixFd){0, ZUNIX_UNSUPPORTED};
#endif
}

/* Portable masks shared with std.unix. They are independent of OS constants. */
enum {
    ZUNIX_READABLE = 1u << 0,
    ZUNIX_WRITABLE = 1u << 1,
    ZUNIX_POLL_ERROR = 1u << 2,
    ZUNIX_HANGUP = 1u << 3,
    ZUNIX_INVALID_FD = 1u << 4,
    ZUNIX_PROT_READ = 1u << 0,
    ZUNIX_PROT_WRITE = 1u << 1,
    ZUNIX_PROT_EXEC = 1u << 2,
    ZUNIX_MAP_PRIVATE = 0,
    ZUNIX_MAP_SHARED = 1,
};

/* Library limit per stream message, even where the kernel permits more. */
enum { ZUNIX_MAX_FDS = 64 };

#if !defined(__linux__) || !defined(SOCK_CLOEXEC) || !defined(MSG_CMSG_CLOEXEC)
static int set_cloexec(int fd) {
    return fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 ? errno : 0;
}
#endif

static UnixFd fd_result(int fd) {
    return fd < 0 ? (UnixFd){0, errno} : (UnixFd){fd, 0};
}

static UnixIo io_result(ssize_t count) {
    return count < 0 ? (UnixIo){0, errno} : (UnixIo){(uintptr_t)count, 0};
}

UnixFd zstd_unix_dup(int32_t fd) {
    /* Let the kernel choose any available descriptor at or above zero. */
    return fd_result(fcntl(fd, F_DUPFD_CLOEXEC, 0));
}

int32_t zstd_unix_close(int32_t fd) {
    return close(fd) < 0 ? errno : 0;
}

/* A positive result is an errno; zero means CLOEXEC is set. */
int32_t zstd_unix_check_cloexec(int32_t fd) {
    int flags = fcntl(fd, F_GETFD);
    if (flags < 0) return errno;
    return (flags & FD_CLOEXEC) ? 0 : EINVAL;
}

static UnixPair pair_result(const int fds[2], int code) {
    if (!code) return (UnixPair){fds[0], fds[1], 0};
    close(fds[0]);
    close(fds[1]);
    return (UnixPair){0, 0, code};
}

UnixPair zstd_unix_pipe(void) {
    int fds[2];
#ifdef __linux__
    if (pipe2(fds, O_CLOEXEC) != 0) return (UnixPair){0, 0, errno};
    return pair_result(fds, 0);
#else
    if (pipe(fds) != 0) return (UnixPair){0, 0, errno};
    int code = set_cloexec(fds[0]);
    return pair_result(fds, code ? code : set_cloexec(fds[1]));
#endif
}

UnixIo zstd_unix_read(int32_t fd, uint8_t *target, uintptr_t length) {
    if (length > (uintptr_t)SSIZE_MAX) return (UnixIo){0, EOVERFLOW};
    return io_result(read(fd, target, length));
}

UnixIo zstd_unix_write(int32_t fd, uint8_t *source, uintptr_t length) {
    if (length > (uintptr_t)SSIZE_MAX) return (UnixIo){0, EOVERFLOW};
    return io_result(write(fd, source, length));
}

static short poll_interests(uint32_t interests) {
    short flags = 0;
    if (interests & ZUNIX_READABLE) flags |= POLLIN;
    if (interests & ZUNIX_WRITABLE) flags |= POLLOUT;
    return flags;
}

static uint32_t poll_events(short flags) {
    uint32_t events = 0;
    if (flags & POLLIN) events |= ZUNIX_READABLE;
    if (flags & POLLOUT) events |= ZUNIX_WRITABLE;
    if (flags & POLLERR) events |= ZUNIX_POLL_ERROR;
    if (flags & POLLHUP) events |= ZUNIX_HANGUP;
    if (flags & POLLNVAL) events |= ZUNIX_INVALID_FD;
    return events;
}

UnixIo zstd_unix_poll(uint8_t *raw_entries, uintptr_t count, int32_t timeout) {
    nfds_t n = (nfds_t)count;
    if ((uintptr_t)n != count || count > SIZE_MAX / sizeof(struct pollfd) || count > SIZE_MAX / sizeof(UnixPollFd)) {
        return (UnixIo){0, EOVERFLOW};
    }
    if (count == 0) return io_result(poll(NULL, 0, timeout));
    struct pollfd *native = calloc(count, sizeof(*native));
    if (!native) return (UnixIo){0, ENOMEM};
    for (uintptr_t i = 0; i < count; ++i) {
        UnixPollFd entry;
        memcpy(&entry, raw_entries + i * sizeof(entry), sizeof(entry));
        native[i].fd = entry.fd;
        native[i].events = poll_interests(entry.interests);
    }
    UnixIo result = io_result(poll(native, n, timeout));
    for (uintptr_t i = 0; i < count; ++i) {
        uint32_t events = result.code == 0 ? poll_events(native[i].revents) : 0;
        memcpy(raw_entries + i * sizeof(UnixPollFd) + offsetof(UnixPollFd, events),
               &events, sizeof(events));
    }
    free(native);
    return result;
}

static UnixMap map(int fd, uintptr_t length, off_t offset, uint32_t prot, int flags) {
    if (length == 0 || length > (uintptr_t)PTRDIFF_MAX) return (UnixMap){NULL, EINVAL};
    int native_prot = PROT_NONE;
    if (prot & ZUNIX_PROT_READ) native_prot |= PROT_READ;
    if (prot & ZUNIX_PROT_WRITE) native_prot |= PROT_WRITE;
    if (prot & ZUNIX_PROT_EXEC) native_prot |= PROT_EXEC;
    void *address = mmap(NULL, length, native_prot, flags, fd, offset);
    if (address == MAP_FAILED) return (UnixMap){NULL, errno};
    /* Checked Zeo slices require a non-null, non-wrapping address range. */
    if (!address || length > UINTPTR_MAX - (uintptr_t)address) {
        munmap(address, length);
        return (UnixMap){NULL, EOVERFLOW};
    }
    return (UnixMap){address, 0};
}

static int map_visibility(uint32_t visibility) {
    return visibility == ZUNIX_MAP_SHARED ? MAP_SHARED : MAP_PRIVATE;
}

UnixMap zstd_unix_map_anonymous(uintptr_t length, uint32_t prot, uint32_t visibility) {
    /* Anonymous mmap uses no fd and starts at offset zero. */
    return map(-1, length, 0, prot, map_visibility(visibility) | MAP_ANONYMOUS);
}

UnixMap zstd_unix_map_fd(int32_t fd, uintptr_t length, uint64_t offset,
                        uint32_t prot, uint32_t visibility) {
    _Static_assert(sizeof(off_t) == sizeof(int64_t), "std.unix needs 64-bit off_t");
    if (offset > INT64_MAX || length > (uint64_t)INT64_MAX - offset) {
        return (UnixMap){NULL, EOVERFLOW};
    }
    return map(fd, length, (off_t)offset, prot, map_visibility(visibility));
}

int32_t zstd_unix_unmap(uint8_t *address, uintptr_t length) {
    return munmap(address, length) < 0 ? errno : 0;
}

uintptr_t zstd_unix_fionread(void) { return FIONREAD; }

static UnixIoctl ioctl_result(int value) {
    return value < 0 ? (UnixIoctl){0, errno} : (UnixIoctl){value, 0};
}

UnixIoctl ioctl_ptr(int32_t fd, uintptr_t request, uint8_t *arg) {
    return ioctl_result(ioctl(fd, (unsigned long)request, arg));
}

UnixIoctl ioctl_int(int32_t fd, uintptr_t request, int32_t arg) {
    return ioctl_result(ioctl(fd, (unsigned long)request, (int)arg));
}

static socklen_t unix_address(struct sockaddr_un *out, const void *path, uintptr_t length) {
    if (length == 0 || length >= sizeof(out->sun_path) || memchr(path, '\0', length)) {
        return 0;
    }
    *out = (struct sockaddr_un){0};
    out->sun_family = AF_UNIX;
    memcpy(out->sun_path, path, length);
    size_t address_length = offsetof(struct sockaddr_un, sun_path) + length + 1;
#ifdef __APPLE__
    out->sun_len = (uint8_t)address_length;
#endif
    return (socklen_t)address_length;
}

static int socket_type(void) {
#ifdef SOCK_CLOEXEC
    return SOCK_STREAM | SOCK_CLOEXEC;
#else
    return SOCK_STREAM;
#endif
}

static int finish_socket(int fd) {
#ifndef SOCK_CLOEXEC
    int code = set_cloexec(fd);
    if (code) return code;
#endif
#ifndef MSG_NOSIGNAL
    /* Suppress SIGPIPE on systems that expose a socket option instead. */
    int enabled = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) < 0) return errno;
#endif
    (void)fd;
    return 0;
}

static UnixFd socket_result(int fd, int code) {
    if (!code) return (UnixFd){fd, 0};
    close(fd);
    return (UnixFd){0, code};
}

UnixFd zstd_unix_bind(uint8_t *path, uintptr_t length, int32_t backlog) {
    struct sockaddr_un address;
    socklen_t size = unix_address(&address, path, length);
    if (!size) return (UnixFd){0, ZUNIX_INVALID_PATH};
    int fd = socket(AF_UNIX, socket_type(), 0);
    if (fd < 0) return fd_result(fd);
    int code = finish_socket(fd);
    if (!code && bind(fd, (const struct sockaddr *)&address, size) < 0) code = errno;
    if (!code && listen(fd, backlog) < 0) {
        code = errno;
        unlink(address.sun_path);
    }
    return socket_result(fd, code);
}

UnixFd zstd_unix_connect(uint8_t *path, uintptr_t length) {
    struct sockaddr_un address;
    socklen_t size = unix_address(&address, path, length);
    if (!size) return (UnixFd){0, ZUNIX_INVALID_PATH};
    int fd = socket(AF_UNIX, socket_type(), 0);
    if (fd < 0) return fd_result(fd);
    int code = finish_socket(fd);
    if (!code && connect(fd, (const struct sockaddr *)&address, size) < 0) code = errno;
    return socket_result(fd, code);
}

UnixFd zstd_unix_accept(int32_t listener) {
#ifdef __linux__
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    if (fd < 0) return fd_result(fd);
#else
    int fd = accept(listener, NULL, NULL);
    if (fd < 0) return fd_result(fd);
#ifdef SOCK_CLOEXEC
    /* accept does not inherit SOCK_CLOEXEC. */
    int code = set_cloexec(fd);
    if (code) return socket_result(fd, code);
#endif
#endif
    return socket_result(fd, finish_socket(fd));
}

UnixPair zstd_unix_socketpair(void) {
    int fds[2];
    if (socketpair(AF_UNIX, socket_type(), 0, fds) < 0) return (UnixPair){0, 0, errno};
    int code = finish_socket(fds[0]);
    return pair_result(fds, code ? code : finish_socket(fds[1]));
}

static int send_flags(void) {
#ifdef MSG_NOSIGNAL
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

typedef union {
    struct cmsghdr alignment;
    unsigned char bytes[CMSG_SPACE(sizeof(int) * ZUNIX_MAX_FDS)];
} Control;

#ifdef __linux__
/* Linux 6.5+ delivers opt-in SO_PASSPIDFD handles as SOL_SOCKET/SCM_PIDFD (0x04),
 * even when compiled against older glibc headers that omit the macro. */
#ifndef SCM_PIDFD
#define SCM_PIDFD 4
#endif
#endif

#ifdef __APPLE__
/* XNU installs rights before copying out the control data. Reserve space for
 * a full kernel record, including its 512-descriptor limit and mbuf alignment. */
enum { ZUNIX_DARWIN_CONTROL_BYTES = 4096 };
typedef union {
    struct cmsghdr alignment;
    unsigned char bytes[ZUNIX_DARWIN_CONTROL_BYTES];
} RecvControl;
#elif defined(__linux__)
/* Reserve room for an opt-in SCM_PIDFD record alongside 64 SCM_RIGHTS handles. */
typedef union {
    struct cmsghdr alignment;
    unsigned char bytes[CMSG_SPACE(sizeof(int) * ZUNIX_MAX_FDS) + CMSG_SPACE(sizeof(int))];
} RecvControl;
#else
typedef Control RecvControl;
#endif

UnixIo zstd_unix_send(int32_t fd, uint8_t *source, uintptr_t length,
                      uint8_t *fds, uintptr_t count) {
    if (length > (uintptr_t)SSIZE_MAX) return (UnixIo){0, EOVERFLOW};
    if (count == 0) return io_result(send(fd, source, length, send_flags()));
    if (length == 0 || count > ZUNIX_MAX_FDS) return (UnixIo){0, EINVAL};

    struct iovec payload = {.iov_base = (void *)source, .iov_len = length};
    Control control = {0};
    struct msghdr message = {
        .msg_iov = &payload, .msg_iovlen = 1,
        .msg_control = control.bytes, .msg_controllen = CMSG_SPACE(count * sizeof(int)),
    };
    struct cmsghdr *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(count * sizeof(int));
    memcpy(CMSG_DATA(header), fds, count * sizeof(int));
    return io_result(sendmsg(fd, &message, send_flags()));
}

static uintptr_t collect_rights(struct msghdr *message, int32_t *fds) {
    uintptr_t count = 0;
    const unsigned char *end = (unsigned char *)message->msg_control + message->msg_controllen;
    for (struct cmsghdr *header = CMSG_FIRSTHDR(message); header;
         header = CMSG_NXTHDR(message, header)) {
        /* The kernel returns control records and lengths in the native ABI. */
        if (header->cmsg_level != SOL_SOCKET) continue;
#ifdef SCM_PIDFD
        if (header->cmsg_type == SCM_PIDFD) {
            const unsigned char *bytes = CMSG_DATA(header);
            if (bytes > end || header->cmsg_len < CMSG_LEN(0)) {
                message->msg_flags |= MSG_CTRUNC;
                break;
            }
            uintptr_t size = header->cmsg_len - CMSG_LEN(0);
            if (size > (uintptr_t)(end - bytes)) {
                size = (uintptr_t)(end - bytes);
                message->msg_flags |= MSG_CTRUNC;
            }
            if (size != sizeof(int)) {
                message->msg_flags |= MSG_CTRUNC;
            }
            for (uintptr_t i = 0; i < size / sizeof(int); ++i) {
                int pidfd;
                memcpy(&pidfd, bytes + i * sizeof(pidfd), sizeof(pidfd));
                if (pidfd >= 0) close(pidfd);
            }
            continue;
        }
#endif
        if (header->cmsg_type != SCM_RIGHTS) continue;
        const unsigned char *bytes = CMSG_DATA(header);
        if (bytes > end || header->cmsg_len < CMSG_LEN(0)) {
            message->msg_flags |= MSG_CTRUNC;
            break;
        }
        uintptr_t size = header->cmsg_len - CMSG_LEN(0);
        if (size > (uintptr_t)(end - bytes)) {
            size = (uintptr_t)(end - bytes);
            message->msg_flags |= MSG_CTRUNC;
        }
        for (uintptr_t i = 0; i < size / sizeof(int); ++i) {
            int fd;
            memcpy(&fd, bytes + i * sizeof(fd), sizeof(fd));
            if (count == ZUNIX_MAX_FDS) {
                close(fd);
                message->msg_flags |= MSG_CTRUNC;
            } else {
                fds[count++] = fd;
            }
        }
    }
    return count;
}

UnixMessage zstd_unix_recv(int32_t fd, uint8_t *target, uintptr_t length,
                           uint8_t *fds, uintptr_t capacity) {
    if (length == 0 || capacity > ZUNIX_MAX_FDS) return (UnixMessage){0, 0, EINVAL};
    if (length > (uintptr_t)SSIZE_MAX) return (UnixMessage){0, 0, EOVERFLOW};
    struct iovec payload = {.iov_base = target, .iov_len = length};
    RecvControl control = {0};
    struct msghdr message = {
        .msg_iov = &payload, .msg_iovlen = 1,
        .msg_control = control.bytes, .msg_controllen = sizeof(control.bytes),
    };
#ifdef MSG_CMSG_CLOEXEC
    ssize_t bytes = recvmsg(fd, &message, MSG_CMSG_CLOEXEC);
#else
    ssize_t bytes = recvmsg(fd, &message, 0);
#endif
    if (bytes < 0) return (UnixMessage){0, 0, errno};

    int32_t received[ZUNIX_MAX_FDS];
    uintptr_t count = collect_rights(&message, received);
    int code = 0;
    if ((message.msg_flags & MSG_CTRUNC) || count > capacity) code = ZUNIX_TRUNCATED_CONTROL;
#ifndef MSG_CMSG_CLOEXEC
    for (uintptr_t i = 0; i < count && !code; ++i) code = set_cloexec(received[i]);
#endif
    if (code) {
        for (uintptr_t i = 0; i < count; ++i) close(received[i]);
        return (UnixMessage){(uintptr_t)bytes, 0, code};
    }
    memcpy(fds, received, count * sizeof(received[0]));
    return (UnixMessage){(uintptr_t)bytes, count, 0};
}

#endif
