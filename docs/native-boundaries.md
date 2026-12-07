# Native adapter boundaries

## Hosted reactor

The public reactor, timer, TCP, UDP, and DNS operations already drive tasks,
timeouts, cancellation requests, typed errors, and borrowed-buffer release in
Zeo. The remaining `packages/std/src/native/reactor.c` owns libuv handles and
requests. Its callbacks mark terminal completion, stop reads, and defer freeing
handles until libuv close callbacks have run. A cancelled write can still hold
its source buffer until its completion callback; cancellation alone does not
end that borrow.

Moving this state into Zeo through direct libuv calls currently gives no
compiler-checked way to tie a retained C callback, its pinned context, and its
borrowed buffers to the eventual completion or close event. Raw-pointer C
callbacks are expressible, but their lifetime contract remains manual. Keep
this narrow C adapter until that contract is proved by a two-host fixture;
moving only individual `uv_run` or callback calls would add crossings without
removing the native ownership state.

The hosted consumer's 33 tests passed on Windows x64 and WSL Linux x64 after
this review, including timer, TCP, UDP, DNS, cancellation, and borrowed-buffer
cases. The existing paired server benchmark in
`zeo-projects/async-web-server/bench/KEEPALIVE-2026-09-26.md`
measured median Zeo/C throughput of 63,953/64,652 requests per second on
Windows and 65,613/67,416 on WSL. That is a baseline for a future migration,
not a measurement of a new backend: this review leaves the reactor unchanged.

## Unix primitives

The Unix adapter translates portable flags and owns the native layouts for
`poll`, `mmap`, and socket control messages. Zeo owns public validation,
linear handles, and typed errors. The [Unix interop guide](unix-interop.md)
describes descriptor transfer, mapping borrows, and the platform matrix.

## Hosted HTTP client

`packages/http/src/client/client.zeo` owns the public request and response
resources, methods, policy choices, and error mapping. The native adapter owns
libcurl's multi handle, libuv socket polls, and the upload/download queues.
libcurl retains socket, timer, header, body, and upload callbacks; a paused
transfer can resume after the caller's current Zeo function returns. Cleanup
must remove the easy handle, close every libuv poll, and wipe the copied client
certificate password before freeing callback state.

Direct Zeo binding cannot yet prove the lifetime of this retained callback
state or its buffers. In addition, `curl_easy_setopt` and `curl_multi_setopt`
are variadic, so each option would still need a typed native adapter. Keep the
existing C implementation until a retained-callback proof and typed option
boundary can replace a meaningful portion without weakening TLS verification,
streaming, cancellation, or cleanup. Moving just one callback would add an ABI
crossing while leaving the same C-owned client state in place.

The package's four tests and its local TLS client fixture passed on Windows x64
and WSL Linux x64 after this review. The fixture covers HTTP/1.1 and HTTP/2,
verified TLS, redirects, cookies, proxies, uploads, downloads, and error paths.
No native HTTP code changed, so no new throughput comparison is claimed.
