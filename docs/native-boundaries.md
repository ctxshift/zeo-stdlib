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
