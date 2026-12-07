# Zeo standard library workspace

This repository is an independent Zeo source-package workspace. `packages/core`
is reserved for portable code that needs no OS, heap, or scheduler. `packages/std`
depends on core and provides hosted console output. `packages/http` is an opt-in
HTTPS client backed by pinned native assets. The [Core API](docs/core-api.md)
covers portable text, bytes, numbers, paths, and URLs.
The [library code and test review](docs/library-code-quality.md) records the
current cleanup and compiler features needed for clearer source and tests.
The [import guide](docs/imports.md) maps portable Core, hosted std, and HTTP
names to their manifest dependencies.

For a new application, run `zeo init DIRECTORY`, enter the directory, then run
`zeo fetch package.toml`. While this repository is private, install GitHub CLI
and run `gh auth login` first with an account that can read it. The default
first-party release source is `ctxshift/zeo-stdlib`. Initialization selects
the compatible `zeo-std` preview;
fetch writes `package.lock` with exact source hashes. Commit the lockfile and use
`--locked` when building. Add HTTP under the generated `[dependencies]` section
when needed:

```toml
http = { registry = "zeo", package = "zeo-http", version = "0.2.5" }
```

The [0.2.5 HTTP preview record](docs/releases/0.2.5-http-command-exit.md) covers
the current WASI HTTP release and verification. The [0.2.0 preview notes](docs/releases/0.2.0-preview.md)
describe the earlier native API and migration. The [archive smoke test](scripts/smoke-preview.py)
and [MVP gate](scripts/run-mvp-gate.py) check fresh installs on Windows x64 and
Linux x64.

Use an installed `zeo` executable and a C11 toolchain. On Windows, configure
installed x64 MSVC tools once in an ordinary PowerShell session:

```powershell
Invoke-Expression (& zeo env powershell)
```

If `package.toml` reports `unknown field minimum-compiler-version`, the active
compiler binary predates manifest support. An older binary may still report
`zeo 0.2.0`; rebuild the current compiler checkout and reinstall the VS Code
extension so its bundled language server is current too. The compiler's
`target/debug` and `target/release` binaries are separate builds.

From this directory, run the package and consumer checks:

```text
zeo check packages/core/package.toml
zeo test packages/core/package.toml --profile iteration
zeo test packages/core/package.toml --list
zeo test packages/core/package.toml --filter "decimal digit count"
zeo lock packages/std/package.toml
zeo check packages/std/package.toml --locked
zeo test packages/std/package.toml --profile iteration --locked
zeo lock tests/consumer/package.toml
zeo check tests/consumer/package.toml --locked
zeo test tests/consumer/package.toml --profile iteration --locked
python scripts/verify-testing.py --zeo PATH_TO_ZEO
zeo run tests/consumer/package.toml --target app --profile iteration --locked
zeo build tests/consumer/package.toml -o tests/consumer/build/app.exe --target app --profile iteration --locked
```

The consumer depends on `std` only through `package.toml`; `std` depends on
`core`. Consumer source uses `use std;` and calls members such as
`std.testing.expect(...)`; the manifest dependency does not import a name into
source. Portable projects omit both the dependency and import, with no
`no_std` mode needed. Its build outputs stay under `tests/consumer/build/`. No command uses a
compiler-repository script or imports compiler implementation code. The public
`std.console` module provides `print`, `println`, `eprint`, and `eprintln` for
UTF-8 Text. Output uses fixed local storage and reports native write errors.
`std.udp` exposes owned sockets through `bind`, `send_to`, `receive_from`, and
consuming `close`. A bound socket reports its actual port through `local_port`.
Send and receive use the application-owned `std.reactor.Loop`; callers provide
payload and sender-address storage, a cancellation token, and a timeout. The
receive result includes the sender address length and port. A short payload
buffer reports a typed truncation error, and sender-address storage is checked
before receiving a datagram.

The [Unix interop guide](docs/unix-interop.md) covers file descriptors,
mapped memory, and local sockets with descriptor passing.

For async commands, `std.reactor.run::<Task<root>>()` opens and drives a
caller-defined root with signature `async fn root(&std.reactor.Loop, CancelToken)
-> T`. `std.reactor.run_with::<Task<root>, Config>(&config)` also passes borrowed
application context as a third argument. Both return `RunResult<T>`, which holds
an open error or the root output with a `RunReport` of any wait and close errors.
Zeo 0.3.2 rejects `Result<T, E>` in generic type arguments. To return a
success or failure from either runner, use an enum or struct such as
`RootOutcome` in the [runner consumer](tests/consumer/src/tests/runner/runner.zeo).
The WASI consumer runs the same API as a command component. A reactor wait
failure requests the root's `CancelToken`, then waits for its cleanup before
closing the loop. The root must observe cancellation and finish pending
operations before shutdown can complete.

The [MVP specification](docs/mvp-spec.md) defines the developer stories,
implementation decisions, and release tests. The [scope and release proof](docs/mvp-scope.md)
summarize the planned Core, hosted, and HTTP packages and staged preview path.
The [consumer contracts](docs/consumer-contracts.md) show the current public
package examples and reproducible compiler gaps.

With Zeo 0.3.2, `core.ascii`, `core.binary`, `core.bits`, `core.bytes`, `core.ring`,
`core.text`, `core.path`, `core.url`, `core.time`, and `core.testing` support direct-Wasm builds for
`wasm32-freestanding` and `wasm64-freestanding` without C or heap allocation.
`core.decimal` keeps its C float conversion sources for hosted and WASI builds
until pure-Zeo conversion is available. Run the verification script from the
repository root with a Node.js runtime that supports WebAssembly memory64 and a
configured host C toolchain. [Core verification procedure](docs/core-api.md#freestanding-direct-wasm)

```sh
python scripts/verify-freestanding-core.py --zeo PATH_TO_ZEO
```

For WASI Preview 3, Core compiles its portable decimal C helpers from
`common-sources`. The [independent WASI Core consumer](tests/wasi-core-consumer/package.toml)
runs a command component and named guest tests on Windows and WSL. From that
directory, use `zeo lock`, `zeo test --target app --locked`, and
`zeo run --target app --locked` after `zeo setup wasm`. Hosted `std` now has
WASI console, process, clock, random, file, DNS, TCP, UDP, HTTP, and structured
one-shot timer backends. The
timer reactor waits on WASI subtasks and drains cancellation before releasing
borrowed storage. Run
`python scripts/verify-wasi-std.py --zeo PATH_TO_ZEO` on each host to check the
[independent std consumer](tests/wasi-std-consumer/package.toml), including
grant denial, concurrent timers, cancellation, and a shipping build. File
streams and terminal errors are covered there and by
`python scripts/verify-wasi-file-export.py --zeo PATH_TO_ZEO`.
The [consumer acceptance record](docs/wasi-consumer-acceptance.md) covers the
0.3.0 compatibility checks and the 0.3.1 two-host std consumer gate; see the
[backend plan](docs/wasi-backends.md) for the target boundary.
The [portable std consumer](tests/portable-std-consumer/package.toml) uses one
Zeo source for a host executable and a WASI component. Run
`python scripts/verify-portable-std.py --zeo PATH_TO_ZEO` with the native C
toolchain configured to check both builds, runs, and named tests. The selected
backend supplies console, process, and clock operations without target checks
in the application or public library module.
