# WASI 0.3 library backend plan

Status: Core and hosted std console/process/clock/random and structured timer
backends implemented; filesystem, streamed async I/O, networking, and HTTP
backends planned. The
approved [Zeo component developer-experience plan](https://github.com/ctxshift/zeo/blob/main/docs/wasi-components-plan.md)
defines the build, WIT, host, and validation contract.

Core algorithms should remain source-compatible where their semantics do not
depend on the host. Its native decimal conversion helpers must compile and
pass the same numeric and allocation tests on wasm32. Hosted `std` and `http`
need target-selected implementations: WASI imports for console, process,
clocks, random, preopened files, async I/O, sockets, and HTTP. A component
must never link the current Windows/Linux libuv or libcurl assets.

Core declares its portable decimal C sources in `native-sources` for hosts and
`wasi-sources` for components. Zeo compiles the latter with the pinned WASI SDK
and permits Core's package-local C declarations to bind those shims. The
independent [WASI Core consumer](../tests/wasi-core-consumer/package.toml)
exercises float boundaries, bounded allocation, JSON ownership, URL and path
operations, and named guest tests. Run `zeo lock`, `zeo test --target app`, and
`zeo run --target app` from that project using a compiler with `wasi-sources`
support. Host C assets are excluded from component links.

The std package selects WASI shims for console writes, CLI arguments and
environment, monotonic and wall clocks, and secure random fill. Its public Zeo
types retain ownership and typed results. A missing initial working directory
returns `std.process.ErrorKind.Unavailable`; an ungranted environment variable
returns `Option.None`. Run `python scripts/verify-wasi-std.py --zeo PATH` on
Windows or WSL to build the [WASI std consumer](../tests/wasi-std-consumer/package.toml),
check UTF-8 console output, process inputs, clocks, random bytes, a shipping
build, and an environment test that fails at its Zeo source line without
`--allow-env` and passes with the grant.

The initial WASI reactor uses Preview 3 monotonic-clock subtasks and a
persistent waitable set. `std.reactor.wait` suspends the guest until a timer or
deadline completes; `std.timer.sleep_for` and `sleep_until` retain the same Zeo
task scope and cancellation API as the native backend. The independent
consumer tests a pending timer, three concurrent scoped timers, and
cancellation that finishes before a borrowed buffer is released on both
hosts. This is an integration fixture, not the finished application API: the
consumer still calls `task.poll` and `reactor.wait` explicitly. Before closing
the async backend issues, Zeo must bridge async WIT exports to the Component
Model callback ABI, returning `WAIT(waitable-set)` when work is pending and
resuming Zeo tasks when the host invokes the callback. Applications should
await work inside structured scopes without writing a pump. A small guest
adapter will still map waitable events to Zeo task frames. Timers do not
provide network or file readiness yet.

Keep Zeo ownership visible at the public API. WIT owned resources consume
owners, borrowed handles stay within their scope, and streamed operations
expose both partial data and their terminal result. Cancellation must complete
native or host work before borrowed storage is released. A missing world
import or host grant is a typed, diagnosable outcome; an unsupported native
operation must not acquire an implicit emulation or unrestricted host access.

The release gate is an independent command consumer and an HTTP service
consumer on Windows x64 and WSL Linux x64. Each must fetch locked packages,
run named guest tests, and exercise iteration and shipping builds against
tested WASI 0.3.0 and 0.3.1 toolchains and runtimes. Record exact package,
WIT, SDK, and host versions with the results.
