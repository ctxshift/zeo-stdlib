# WASI 0.3 library backend plan

Status: Core, hosted std console/process/clock/random, structured timers,
preopened files/directories, file byte streams, DNS, TCP, UDP, and HTTP
backends are implemented for WASI 0.3.0. Independent 0.3.1 consumers await a
matching pinned SDK/sysroot and compiler command gate. The
approved [Zeo component developer-experience plan](https://github.com/ctxshift/zeo/blob/main/docs/wasi-components-plan.md)
defines the build, WIT, host, and validation contract.

Core algorithms should remain source-compatible where their semantics do not
depend on the host. Its native decimal conversion helpers must compile and
pass the same numeric and allocation tests on wasm32. Hosted `std` and `http`
need target-selected implementations: WASI imports for console, process,
clocks, random, preopened files, async I/O, sockets, and HTTP. A component
must never link the current Windows/Linux libuv or libcurl assets.

## Backend boundary

Public Zeo modules define the API, ownership rules, and typed errors once.
They do not select a target or import a WASI interface directly. Package C
sources provide the narrow native ABI declared by those modules: portable C
goes in `common-sources`, host implementations in `native-sources`, and WASI
implementations in `wasi-sources`. The compiler selects and verifies sources
for the target. C declarations bind to a backend selected from their own
package; a dependency cannot grant another package raw C imports.

Each backend must implement the same C symbol signatures and resource lifetime
contract for a public operation. If a host capability is unavailable, its
implementation reports that through the public result type. Until a backend
exists, the corresponding operation is unsupported for components and must be
tracked as unfinished work; it must not silently use a host archive or a
different public signature. HTTP remains in its separate package so ordinary
`std` consumers do not inherit its native TLS dependency.

The [portable std consumer](../tests/portable-std-consumer/package.toml) has a
single Zeo source and host/component targets. The
[`verify-portable-std.py`](../scripts/verify-portable-std.py) gate builds, runs,
and tests that source against both backends. It covers console, process, and
clock behavior; expand it as additional backends become available. The
component build must continue to exclude host libuv and libcurl assets.

Core declares its portable decimal C sources once in `common-sources`. Zeo
compiles them with the selected host or WASI toolchain and permits Core's
package-local C declarations to bind those shims. The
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

`std.process.environment_count` and `environment_entry` enumerate only the
variables the host exposes to the guest. `std.process.Command.new` returns
`Unsupported`. `std.console.is_tty` checks for the selected stdout or stderr
terminal capability and returns false when the host supplies only a stream.

The synchronous filesystem backend uses the WASI SDK libc over host-preopened directories.
Existing `std.file` ownership, partial reads and writes, seek, flush, close,
bounded whole-file reads, metadata, listing, create/remove, and rename keep
their public Zeo contract. Guest tests deny `/input` without a grant and
exercise files and directories through `/input` only when
`--allow-dir HOST::/input` is supplied. `std.file.open_stream`,
`read_stream_some`, `write_stream_some`, and `close_stream` use a separate WASI
descriptor backend with host-managed byte streams and a terminal future.
`close_stream` consumes the file and reports the terminal error after partial
reads or writes. Stream mode supports read, write, and append; `ReadWrite`
returns `UnsupportedMode`. The native backend implements the same API using
ordinary file handles. The command consumer verifies partial data, EOF,
terminal errors, and denied paths, while a custom async WIT export exercises
the same API in an exported task. Run `python scripts/verify-wasi-file-export.py --zeo
PATH` alongside `verify-wasi-std.py` on Windows and WSL.

The initial WASI reactor uses Preview 3 monotonic-clock subtasks and a
persistent waitable set. `std.reactor.wait` suspends the guest until a timer or
deadline completes; `std.timer.sleep_for` and `sleep_until` retain the same Zeo
task scope and cancellation API as the native backend. The independent
consumer tests a pending timer, three concurrent scoped timers, and
cancellation that finishes before a borrowed buffer is released on both
hosts. Command tests still use `task.poll` and `reactor.wait`; an independent
async WIT export uses host callbacks to resume concurrent scoped timers and
cancellation without an application pump. Timers do not provide network or
file readiness yet.

`std.dns.resolve` uses WASI name lookup and keeps the existing owned result
iterator. The host must receive `--allow-net all`; without that grant, the
lookup reports a native capability error. The independent command consumer
checks both cases, buffer capacity, and result release on Windows and WSL.

The HTTP package has a WASI 0.3 client backend for verified HTTPS. A
component selects `zeo:http/command@0.3.0` with native WIT bindings; its Zeo
client API streams uploads and responses through caller storage. The backend
keeps the request's terminal future until the response body reaches EOF;
dropping that future early can truncate a streamed upload. Early close reports
an incomplete body to the host. Native-only client policy controls return the
explicit unsupported code. The independent consumer and grant check run with
`python scripts/verify-wasi-http.py --zeo PATH`.
Explicit `http://` URLs are also supported for local services. A separate
two-host fixture deliberately truncates an HTTP body and verifies that the
guest sees the terminal error after its first bytes;
run `python scripts/verify-wasi-http-error.py --zeo PATH`.
For a 0.3.1 command, the HTTP package now owns the WIT run callback. Set
`world = "zeo:http/command@0.3.1"` and `wit-bindings = "native"` in the target,
depend on `http`, and write `export C fn http_command_main() -> i32` in Zeo.
The application needs no C source. The
[standalone command](../tests/wasi-http-command-consumer/package.toml) calls a
local server, checks response bytes and cleanup, and verifies the network grant
on Windows and WSL with `python scripts/verify-wasi-http-command.py --zeo PATH`.

The separate `zeo-http-service` package holds the WASI 0.3 handler adapter.
It depends on portable Core, so a service component does not inherit hosted
`std` filesystem imports or the outbound HTTP client backend. A Zeo handler
owns one exchange and explicitly reads the request stream, selects response
headers/status, writes the response stream, and finishes it. The two-host
service gate runs with `python scripts/verify-wasi-http-service.py --zeo PATH`.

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
