# Standalone consumer contracts and compiler gaps

These examples separate APIs that work today from contracts that require
compiler or library work. Exact signatures for future modules are fixed by a
compiling consumer when the corresponding capability lands.

## Working package consumers

The independent Core consumer imports `core.ascii`, `core.bytes`, `core.text`,
`core.decimal`, `core.path`, and `core.url` directly.
It passes validated string literals to text, path, URL, and numeric APIs.
It validates borrowed UTF-8 input, copies it into caller-owned fixed storage,
uses the copy, explicitly releases the owner, ends the allocator, and handles
`OutOfMemory` from a smaller storage region. The hosted consumer imports the
same operations through `std`, and its ownership test creates and releases a
C-compatible string. The hosted console tests exercise UTF-8 stdout and stderr
and an observable native write failure. The hosted file consumer exercises
streaming I/O and bounded whole-file reads.

`std.console.read_some` and `read_line` read stdin into a caller-owned
`SliceMut`. `read_some` can return a short read while stdin remains open.
An empty destination performs no I/O. `read_line` includes the LF byte and
preserves a preceding CR. Its result distinguishes a newline, EOF, and a
full destination. After `BufferFull`, the next read resumes at the next
byte. On error, `ReadError.read` gives the number of bytes already stored.
These are blocking byte reads. Callers can validate the returned bytes as
UTF-8 when needed.

Import `std.thread` with `use std.thread as host_thread;` to query the current
OS thread ID and available parallelism. The ID is stable for the lifetime of
the calling thread and can be reused after it exits. Available parallelism is
an estimate for scheduling. `std.process.current_exe` and `current_exe_slice`
return the OS-reported executable path as borrowed UTF-8. A short buffer
reports the required byte count. On WASI, the thread queries report
`Unsupported` and the executable-path query reports `Unavailable`.

The hosted Unix consumer checks pipes, polling, mapping, and socket descriptor
passing on Unix. Windows and WASI consumers check the typed unsupported result.
See the [Unix interop guide](unix-interop.md) for the public contracts.

The independent Core consumer also parses JSON through `core.json`. A caller
supplies an empty `json.Value` backed by fixed storage or creates one with
`json.heap(allocator, node_capacity, text_capacity)`. `json.parse` consumes
that storage and returns an owned tree. It copies object keys, decoded strings,
and exact number spellings, so the input buffer may be released after parsing.
The caller releases the returned tree with `json.release` before ending its
allocator. Parsing releases the supplied storage on error. `json.Limits`
requires explicit input byte, nesting depth, node count, and copied text byte
limits; nesting is also capped at 128 to bound parser stack use. Duplicate
decoded object keys, malformed JSON, and invalid Unicode escapes return a
`ParseError` with an input byte offset. `json.root`, `first`, and `next` traverse
nodes; `key` and `spelling` return borrowed text views tied to the tree.
Serialization is a separate library capability.

After configuring a C11 toolchain, these commands check and run the examples:

```text
zeo lock tests/core-consumer/package.toml
zeo check tests/core-consumer/package.toml --locked
zeo test tests/core-consumer/package.toml --profile shipping --locked
zeo run tests/core-consumer/package.toml --target app --profile iteration --locked
zeo check tests/consumer/package.toml --locked
zeo test tests/consumer/package.toml --profile iteration --locked
```

The Core package tests and independent consumer also pass on Windows x64 and
Ubuntu x64 under WSL with the same source checkout and a native Zeo compiler:

```text
zeo test packages/core/package.toml
zeo run tests/core-consumer/package.toml --profile shipping
```

| Public operation | Storage and ownership | Failure and cleanup |
| --- | --- | --- |
| Core ASCII and byte helpers | Borrow input; retain nothing | Total for valid views |
| `std.text.validate` | Borrows validated bytes | Returns an invalid-UTF-8 error |
| `std.text.copy` | Uses caller-supplied fixed storage and returns an owner | Allocation failure leaves storage available; release the owner before ending the allocator |
| `std.text.c_string` | Owns a copied, zero-terminated buffer | Embedded zero and allocation failure are explicit; release the owner |
| `core.text` operations | Borrow validated Text and return scalar data or borrowed subviews | Bad scalar offsets return typed boundary errors; subviews retain their source borrow |
| `std.console` output | Borrows Text and copies chunks through fixed local storage; no heap capability is needed | Returns a native error code and completed byte count when a write fails |

## Reproducible compiler prerequisites

Run these from the repository root with the current Zeo compiler. The negative
cases are intentionally outside normal `zeo test` discovery; they are evidence
for the linked Chalk issues, not library tests to make green by hiding errors.

| Chalk issue | Command | Current result | Required change |
| --- | --- | --- | --- |
| `zeo-126` | `zeo check tests/compiler-gaps/current-async-loop.zeo` | Succeeds and uses `intrinsic.task.run` to poll through suspension | Wake registration and bounded scopes for native I/O and timers |
| `zeo-127` | `zeo check tests/compiler-gaps/native-asset/package.toml` | `E9000` because `native-sources` must be within `source-root` | Select native source/assets per host and propagate native links through package commands |
| `zeo-128` | `zeo lock tests/compiler-gaps/remote-source/package.toml` | `E9000`: published source is missing from the local cache and must be populated explicitly | Fetch immutable published source and verify locked content |

The native fixture declares a source outside its manifest's `source-root` to
reproduce package-level native source validation. The async example checks
successfully and polls a suspended task without a wakeable operation or
completion protocol. The compiler's C boundary also needs a
reviewed callback path suitable for the chosen reactor before its proof can
pass; that requirement belongs in the async and native-seam work.

## Planned HTTP consumer

The optional HTTP source package does not exist yet. Its consumer contract is
an owned Client with explicit timeout, redirect, cookie, proxy, decompression,
and TLS policies; a Request with methods, headers, and streaming upload; and
an owned streaming Response whose close or cancellation completes native work
before the Client and borrowed buffers are released. The consumer must install
locked native assets and build with normal Zeo commands. The first compiling
HTTP example belongs to the verified-HTTPS slice, after the loop and native
package prerequisites are proved.

## Hosted process inputs

`std.process.argument_count` includes the executable path at index zero.
`argument(index, buffer)` returns `None` beyond the final argument.
`environment(name, buffer)` returns `None` for an unset variable; an empty
value returns empty `Text`. An empty name or one containing a zero byte
returns `InvalidName`. The name's validated UTF-8 bytes are borrowed only
for the native call; there is no fixed 1024-byte staging buffer.
`current_directory(buffer)` returns a path.
All three return borrowed validated UTF-8 `Text` from the caller-owned
`Buffer`. Keep the buffer live and do not reuse or resize it until the text
borrow ends. An undersized buffer returns `InsufficientCapacity` and the
required byte count without truncating. Invalid native text and OS failures
have distinct error kinds; OS failures retain the native code. Windows
converts native UTF-16; Linux reads process arguments from `/proc/self/cmdline`
and uses UTF-8 environment and directory bytes. Programs select their exit
status through their `main() -> i32` return value.

`argument_slice`, `environment_slice`, and `current_directory_slice` accept
`&mut SliceMut` and share the same results and errors. Use
`std.mem.slice_mut_from_array` to supply stack storage. Returned text borrows
the slice, so use it before borrowing the slice for another call.

Use `environment_count()` and `environment_entry(index, buffer)` or
`environment_entry_slice(index, &mut slice)` to read inherited `key=value`
entries, including empty values. An index at or beyond the end returns
`None`. Entries follow host order, which can vary. Each call observes the
current environment. If native code also edits the parent environment,
synchronize those edits with enumeration and subprocess spawning. Windows
excludes its internal per-drive directory records from enumeration. On WASI
only variables exposed by the host are visible.

The standalone `probe_process` target accepts one Unicode argument and an
environment value of `ZSTD_PROCESS_TEST=value Ω`; it returns status 37 when
all process input checks pass. The probe is built and invoked separately
because `zeo test` treats a nonzero exit status as failure.

## Subprocesses

`std.process.Command` owns copied arguments, environment edits, and an optional
working directory. Each spawn inherits the current parent environment by
default. Use `command.env(name, value)` to set or replace a value,
`command.env_remove(name)` to suppress a key, or `command.env_clear()` to discard
inheritance and any previous edits. Later edits win and apply to all future
spawns from the command. An empty value sets an empty variable. Names must be
nonempty and cannot contain `=` or a zero byte. Values cannot contain a zero
byte. Key matching is case-insensitive on Windows and case-sensitive on Unix.
The parent environment is unchanged. Use an absolute executable path when
supplying a different child `PATH` for portable executable selection.
On Windows, an explicit relative executable path is resolved from the child
working directory, including drive-relative paths on the same drive. A rooted
path without a drive uses the child directory's drive or UNC share. These rules
also apply to verbatim working directories. A bare name can also be resolved
through the command's effective `PATH`, with relative entries interpreted
from the child directory. Windows on Arm can supply its own
`PROCESSOR_ARCHITECTURE` entry even after `env_clear()`. Windows may require a short alias to launch with a
working directory beyond its process creation length limit. If a verbatim
working directory would change during Windows path normalization, spawning
returns `Unsupported`. This includes names with a trailing dot or space in
the final component.

A command can spawn several children. Each spawn takes a `ChildStdio` choice
for stdin, stdout, and stderr. `Stdio.Piped` creates an endpoint that the caller
can take once. `ChildReader` and `ChildWriter` own those endpoints independently
of the child. Use `ChildReader.try_read_some` to scan stdout and stderr across
children. With a nonempty buffer it returns `PipePoll.Idle` when no bytes are
ready, `PipePoll.Data(count)` for bytes copied, or `PipePoll.Eof` once the writers
have closed and buffered bytes are drained. The existing `read_some` blocks
while the pipe is idle. `try_read_some` returns `InvalidArgument` for an empty
buffer.

`try_wait` polls for exit without blocking. `wait` waits for the child and closes
its untaken stdin first. Drain piped output while the child can still write,
and close any taken stdin when the child expects EOF. `Child.close` closes
untaken pipes and waits for the child. Exit status distinguishes a normal
exit code from a signal.

Call `command.process_group(true)` before spawning to start a Unix process
group or Windows job. `child.kill()` targets the direct child.
`child.kill_group()` requests forced termination of every remaining group
member, including descendants, even after the leader has exited. A caller can
then wait for the leader and drain the pipes to EOF. A Unix process that leaves
the group is outside this guarantee. Unix retains the leader's process ID
until `Child.close` so group termination remains safe after `wait`.
`kill_group()` on a child started without this option returns
`InvalidArgument`. Closing the child releases the group handle. Use
`kill_group()` before closing if remaining descendants must terminate.

Subprocesses are supported on Windows, Linux, and macOS. On WASI,
`Command.new` returns `Unsupported`. Run
`python scripts/verify-subprocess.py --zeo PATH_TO_ZEO` to exercise real child
processes. The consumer's `wasi` target checks the unsupported result.

`std.console.is_tty(Stream.Stdout)` and `is_tty(Stream.Stderr)` test the
selected output independently. Redirected files and pipes return false.
On WASI, the answer reflects the host's terminal capability for that stream.

## Secure random bytes

`std.random.fill(&mut Buffer)` overwrites the whole caller-owned buffer with
bytes from the operating system's cryptographic random provider. It makes no
Zeo allocation. `std.random.fill_slice(SliceMut)` accepts a mutable slice
with the same behavior. On Windows the provider is CNG and on Linux it is `getrandom`.
Zeo repeats short native fills until the buffer is complete; the native seam
performs one provider call at a time (at most 256 bytes for WASI `getentropy`).
`RandomError` identifies a provider failure and retains its native code.
The caller can retry or report the failure; the operation never promises
useful bytes on error.

## Streaming files

`std.file.open(path, mode)` accepts validated UTF-8 `Text`, rejects embedded
NUL and paths longer than 4095 bytes, and returns an owned `File`. The modes
are read, create and truncate for writing, append, and read/write for an
existing file. Windows converts paths to UTF-16 at the native boundary.

`read_some` fills a caller-owned `Buffer` and reports its byte count and EOF;
`read_exact` fills the whole buffer or returns `UnexpectedEof` with the number
of bytes transferred. `read_some_slice` and `read_exact_slice` accept a
`SliceMut` with the same transfer and error reporting.
`write_some` accepts a borrowed byte slice and may
write at most 4096 bytes per call. `write_all` repeats until the slice is
written or returns the partial count with an error. `seek` returns the new
position, and `flush` reports buffered write failures. `close` consumes the
file even when the native close reports an error, so callers cannot retry a
possibly reused handle.

`read_whole(path, heap, maximum)` takes an explicit heap allocator and reads
no more than `maximum` bytes. It returns `TooLarge` if the file exceeds the
limit, `Allocation` if storage cannot be reserved, or another typed file
error. `contents_view` borrows the logical bytes; `release_contents` consumes
their owner before the allocator ends. The helper reserves up to
`maximum + 1` bytes to detect an oversized file and always closes its file.
Package consumers test missing files, invalid paths, partial and exact reads,
size limits, close failure reporting, and explicit cleanup on both hosts.

`std.file.metadata(path)` reports byte size and file, directory, or other kind.
`File.metadata()` queries the open handle. Flush pending writes before
querying their size. `File.set_len` flushes pending writes, preserves the
file position, and truncates or zero-extends the file to the requested size.
`create_directory_all` creates missing ancestors and accepts existing
directories. A file in the middle of the path is an error.

`std.file.map_read(path)` owns a native read-only file mapping. Its `len()`
is zero for an empty file. Dereferencing `address()` requires unsafe access
and a guarantee that the backing file stays stable and the mapping stays
live. `unmap_read` releases the mapping or returns its owner on failure so
the caller can retry. On WASI, `map_read` returns `Unsupported`.

`create_directory`, `remove_directory`, `remove_file`, and `rename` perform one
filesystem operation and return a typed native error on failure. `open_directory`
returns an owned directory listing; `next_entry` copies one UTF-8 name into a
caller buffer and returns `None` at the end. An insufficient buffer reports its
required byte count without consuming that entry. `next_entry_slice` borrows
an `&mut SliceMut` with the same semantics. `close_directory` consumes
the listing. These operations reject empty, embedded-NUL, and overlong paths.
Unix directory entries that are not UTF-8 return `InvalidText`.

## Wakeable TCP

`std.reactor.open()` creates an application-owned libuv loop. `wait(loop,
maximum_ms)` blocks for native activity or the caller's maximum wait, and
`now_ms(loop)` reads the monotonic clock for deadlines. The caller owns and
closes the loop. The pinned libuv 1.52.1 source can be rebuilt with
`packages/std/src/native/build-libuv.py`. The Windows x64, Linux x64, Linux
arm64, and macOS arm64 archive hashes are in
`packages/std/src/native/assets.sha256`.

`poll_time_ms(loop)` reads the timestamp last refreshed by libuv's event
turn. TCP timeout checks use it so pending sockets share one clock sample per
turn. Use `now_ms(loop)` when an immediate fresh timestamp is needed.

`std.tcp.listen(loop, numeric_host, port, backlog)` binds an IPv4 or IPv6
numeric address; port zero selects an ephemeral port, available through
`local_port`. `accept`, `connect`, `read_some`, `write_some`, and `write_slice` are async tasks.
Multiple cooperative accept tasks may share one listener on the same loop.
Callers poll their running tasks, then call `std.reactor.wait` while pending;
the native loop blocks rather than spinning. The tasks take an explicit
`CancelToken` and an optional nonzero timeout in milliseconds. A zero timeout
means no deadline. Cancellation and timeout return typed errors. `write_some`
transfers at most 4096 bytes and reports the count. `write_slice` has the same
partial-write and cancellation rules for an immutable borrowed `Slice`, so a
static response need not be copied into an owned buffer. `read_some` reports a count
and EOF. A write that is cancelled retains its borrowed buffer until the
native write callback completes. A read stop completes before its borrowed
buffer is released. `close_stream` and `close_listener` consume their socket
owners and wait for native close callbacks. Close sockets before closing the
loop. The independent consumer exercises local connect/accept, transfer,
partial write, timeout, cancellation, and typed invalid-address errors on both
hosts.

## Asynchronous DNS

`std.dns.resolve(loop, hostname, timeout_ms, token)` starts a libuv lookup on
the application-owned loop and yields while it is pending. The hostname is
copied into native request storage before suspension. A successful task returns
an owned `Lookup`; `next(&mut lookup, &mut buffer)` copies each numeric IPv4 or
IPv6 address into caller storage, returning `None` after the last result.
Insufficient capacity reports the required byte count without advancing the
iterator. `release(move lookup)` frees the native results. Cancellation and
timeouts request native cancellation but retain the request and borrowed
hostname until its completion callback runs. Invalid names and native lookup
failures remain distinct typed errors.

## Time values and clocks

`core.time.Duration` stores nanoseconds with checked constructors, addition,
subtraction, and multiplication. `core.time.Utc` is a validated UTC calendar
value. Its RFC 3339 parser accepts `Z` timestamps with optional one to nine
fractional second digits; formatting writes either whole seconds or nine
fractional digits into caller storage. Invalid dates, trailing text, overflow,
and insufficient output capacity return typed errors. Unix-second conversion
supports the four-digit calendar range.

Import the package clock with `use std.time as time;`. `time.now()` yields a
monotonic `Instant` for elapsed measurements and deadlines.
`time.utc_now()` reads the wall clock separately. Both are
available through the independent hosted consumer on Windows x64 and WSL
Linux x64. Timer deadlines use `Instant`, never the adjustable UTC clock.

## One-shot timers and bounded scopes

`std.timer.sleep_for(loop, duration, token)` accepts a checked Core `Duration`;
`sleep_until(loop, deadline, token)` accepts a monotonic `std.time.Instant`.
Both return async tasks. The application polls its running tasks and calls
`std.reactor.wait` while pending; libuv wakes the loop when a timer fires.
Submillisecond durations round up to the next millisecond. Cancellation stops
the native timer and waits for its close callback before the task completes.
The caller then owns the task result and can release borrowed storage. The
independent consumer runs three timers in one bounded `std.task.scoped` group
and separately verifies that a cancelled timer completes before its borrowed
buffer is released on Windows x64 and WSL Linux x64.

## Reactor wakes and shutdown

`std.reactor.waker(&loop)` owns a wake registration for the reactor. Its
`sender()` returns a copyable `WakeSender` that can move to a worker thread.
The worker calls `wake()` after publishing work. `reactor.wait` can then
return so the reactor thread can consume the work. Calls may coalesce into
one pending wake, which the owner clears with `take_pending()`. Close the
`Waker` on the reactor thread. Retained senders report `Closed` after close.

`std.signal.listen_shutdown(&loop)` subscribes to Ctrl-C on Windows and
`SIGINT` and `SIGTERM` on Unix. Drive the reactor and await
`cancel_on_shutdown(&listener, &source, stop_token)` to request cancellation
on the first shutdown signal. The stop token ends the wait during ordinary
application cleanup. Close the listener before closing its loop. WASI
returns `Unsupported` for both wake and shutdown registrations.

Run `python scripts/verify-reactor-events.py --zeo PATH_TO_ZEO` to verify
worker wakes and signal delivery. Use `--target wasi` to check the typed
unsupported results.
