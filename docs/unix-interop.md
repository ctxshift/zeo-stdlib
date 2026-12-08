# Unix interop

`std.unix` exposes blocking Unix primitives for applications that need file
descriptors, mapped memory, or local IPC. Use `unix.supported()` to select a
platform path before opening resources. Native errors carry the host's
`errno` in `UnixError.native_code`. The operations can return `EINTR` and
leave retry decisions to the caller. In particular, treat a descriptor as
consumed after close even if the system reports an error.

## File descriptors and polling

`set_nonblocking` and `set_blocking` change a borrowed descriptor's blocking
mode on Unix. The flag is shared by duplicates of the same open file
description. Coordinate flag changes when several callers share it.

`chmod` accepts `Permissions.from_bits`, which validates POSIX permission and
special bits. `memfd(label, length)` creates a zero-filled anonymous file on
Linux and returns an owned close-on-exec descriptor. Its descriptor can be
used with `map_fd`. On other hosts and WASI, `memfd` reports `Unsupported`.

`pipe` returns independently owned reader and writer `Fd` handles. Schedule
a consuming `close(move fd)` for each handle. `raw(&fd)` exposes the number
while the owner remains live. `from_raw(number)` duplicates a live descriptor
with close-on-exec and leaves ownership of the original with its caller.
`into_raw(move fd)` transfers the close obligation to foreign code. Keep the
number away from foreign calls that would close it or replace the underlying
descriptor during a Zeo borrow.

New, duplicated, accepted, and received descriptors have `FD_CLOEXEC` before
they reach Zeo. Linux uses atomic close-on-exec creation and receipt. Where
the native call lacks an atomic option, the adapter sets the flag with
`fcntl` and closes the descriptors if setup fails. Applications that fork
or exec concurrently with these fallback calls must synchronize fork and exec
with descriptor creation to avoid the intervening inheritance window.

Build a `PollFd` entry from `borrow_fd` and a `PollInterest`. It snapshots
the number, so keep the owner live until `poll` completes. Poll accepts an
immediate, millisecond, or infinite timeout and returns the number of ready
entries. `PollFd.has` reports individual readiness and status bits.
The adapter translates the portable masks to and from `POLLIN`, `POLLOUT`,
`POLLERR`, `POLLHUP`, and `POLLNVAL`. Pipe reads and writes may be partial.
Writing to a pipe with no reader follows the host's `SIGPIPE` policy.

## Mapped memory

`map_anonymous` and `map_fd` return a linear `Mapping`. Call `unmap` to
consume it. If unmapping fails, `UnmapError` returns the native error and the
original mapping so the caller can retry. The adapter translates `Prot` and
`MapVisibility` to `PROT_*` and `MAP_*`. Mappings require a positive length
that fits within the platform's signed address offset range. File offsets must
also fit the platform's file offset range and satisfy its page alignment.

`as_slice` and `as_slice_mut` borrow exactly the requested mapping length
for readable and read-write anonymous mappings, respectively. Their lifetimes
prevent unmapping while a view is live. File-backed pages can change or become
invalid through another descriptor or process. Access those pages through
`mapping_address` and `mapping_len` within an unsafe boundary that ensures
the backing file covers the complete range and remains large enough, and that
the lifetime, protection, and aliasing permit the access.

## Device requests

Invoke `ioctl_ptr` and `ioctl_int` inside an `unsafe` block and call
`.result()` on the returned value to get a typed result. The descriptor must
stay live throughout the call. The request must accept the supplied argument
form. For pointer arguments, provide the required layout, alignment,
readability, writability, and lifetime for the device's access. The caller
must account for any retention, device state changes, and descriptor or
mapping side effects of the request. `fionread_request()` exposes the host
request code for querying pending bytes with a writable native `i32`.

## Local stream sockets

`bind` and `connect` accept UTF-8 filesystem paths that fit the host's
`sun_path` with a terminating zero. Empty paths and interior zero bytes
produce `InvalidPath`. After closing a listener, unlink its socket path
when the application owns the directory entry. Use `socketpair` when both
endpoints can be obtained together and no filesystem name is needed.

`UnixStream.send_with_fds` borrows the source descriptors and sends them
with `SCM_RIGHTS`. It requires at least one payload byte. The caller retains
the source handles. A positive short send transfers the ancillary data with
the bytes written. Continue sending any remaining bytes with ordinary
`write`. Use a framing protocol when message boundaries matter.

`UnixStream.recv_with_fds` takes a writable payload slice with room for
at least one byte and a descriptor capacity. Both calls cap descriptor
counts at `MAX_SCM_RIGHTS_FDS` (64) and report `TooManyFds` when exceeded.
The receive result owns all delivered descriptors. Use `take_fd` to move
each one out in wire order and `release_received` to close any left over.
If the control message is truncated or the caller's capacity is too small,
the receive closes every delivered descriptor before returning
`TruncatedControl`. The error's `transferred` field gives the number of
payload bytes consumed by the call. On macOS the adapter reserves room for a
full kernel control record so it can close descriptors beyond the public limit.
On Linux, opt-in `SCM_PIDFD` descriptors delivered via `SO_PASSPIDFD` are
closed rather than leaked or exposed through `recv_with_fds`.
A successful zero-byte receive signals EOF.

| Target | `std.unix` |
| --- | --- |
| Linux x64 | POSIX implementation with atomic close-on-exec |
| Linux arm64 | POSIX implementation with atomic close-on-exec |
| macOS arm64 | POSIX implementation with close-on-exec fallback where needed |
| Windows x64 | `ErrorKind.Unsupported` |
| WASI | `ErrorKind.Unsupported` |
