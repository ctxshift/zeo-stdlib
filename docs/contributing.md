# Contributing to the Zeo standard library

## Set up the toolchain

Use a current `zeo` executable and a C11 toolchain. On Windows, configure
installed x64 MSVC tools in an ordinary PowerShell session:

```powershell
Invoke-Expression (& zeo env powershell)
```

If a manifest reports `unknown field minimum-compiler-version`, update the
active compiler. Check both the debug and release executables if you have built
the compiler locally. Reinstall the bundled VS Code language server if the
editor still reports the error.

## Check the packages and the native consumer

Run these commands from the repository root:

```sh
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

The standalone consumer resolves Std and its Core dependency from the
manifest. The fixture imports `std` explicitly and stores build outputs
under `tests/consumer/build/`. Run it with the installed compiler.
[Consumer manifest](../tests/consumer/package.toml).

The UDP consumer exercises owned sockets, local port discovery, caller-provided
payload and sender-address buffers, timeouts, cancellation, and typed
truncation. The reactor runner consumer covers opening, driving, and closing a
loop. On a wait error, the runner requests cancellation and drives the root
through cleanup before closing the loop. Zeo 0.3.2 rejects `Result<T, E>`
as a generic type argument. Use an enum or struct such as the fixture's
`RootOutcome` when reproducing the runner on that compiler.
[UDP tests](../tests/consumer/src/tests/udp/udp.zeo) and
[reactor runner tests](../tests/consumer/src/tests/runner/runner.zeo).

The package guide covers HTTP prerequisites and the native and WASI HTTP test
procedures. [HTTP package guide](../packages/http/README.md).

## Verify freestanding Core

Configure the host C toolchain and install a Node.js runtime with WebAssembly
memory64 support. Run this from the repository root:

```sh
python scripts/verify-freestanding-core.py --zeo PATH_TO_ZEO
```

The procedure exercises the supported Core modules with direct Wasm on
`wasm32-freestanding` and `wasm64-freestanding`. Hosted and WASI builds
also compile the C float-conversion helpers in `core.decimal`.
[Freestanding support and verification details](core-api.md#freestanding-direct-wasm).

## Verify WASI Preview 3

Run `zeo setup wasm`. In `tests/wasi-core-consumer`, run `zeo lock`,
`zeo test --target app --locked`, and `zeo run --target app --locked`.
The fixture runs a command component and named guest tests and exercises
Core's portable decimal C helpers. [WASI Core consumer](../tests/wasi-core-consumer/package.toml).

From the repository root, run:

```sh
python scripts/verify-wasi-std.py --zeo PATH_TO_ZEO
python scripts/verify-wasi-file-export.py --zeo PATH_TO_ZEO
python scripts/verify-portable-std.py --zeo PATH_TO_ZEO
```

Run the Std consumer checks on Windows and WSL for two-host acceptance.
They cover grant denial, concurrent timers, cancellation, file streams,
terminal errors, and a shipping build. The portable Std check also needs the
native C toolchain. It builds, runs, and tests the same program as a native
executable and a WASI component.
[WASI Std fixture](../tests/wasi-std-consumer/package.toml),
[portable Std fixture](../tests/portable-std-consumer/package.toml), and
[WASI acceptance record](wasi-consumer-acceptance.md).

## Verify a published preview

The release workflow runs the Core, Std, and HTTP suites on x64 and Arm64.
It also exercises the source archives with a fresh package cache and runs a
local HTTPS and HTTP/2 fixture. Select a compiler release that supports
native Arm64 strict floating point and Windows Arm64 package assets. The
native test workflow can validate a compiler branch or commit before a release.

Use a compiler compatible with the archived preview. Create a fresh project
with `zeo init DIRECTORY`, enter the directory, and run
`zeo fetch package.toml`. The default first-party release source is
`ctxshift/zeo-stdlib`. For a private archive, authenticate GitHub CLI with
`gh auth login` using an account with access. Fetch records exact source
hashes in `package.lock`. Use `--locked` to build against that lockfile.
[Published dependency syntax and compatibility](imports.md).

Use the archived smoke test and MVP gate to check fresh installs on Windows
x64 and Linux x64. The release records describe the native preview and
the WASI HTTP changes.
[Archive smoke test](../scripts/smoke-preview.py),
[MVP gate](../scripts/run-mvp-gate.py),
[0.2.0 preview](releases/0.2.0-preview.md), and
[0.2.5 HTTP preview](releases/0.2.5-http-command-exit.md).

## Design and maintenance

- [MVP specification](mvp-spec.md) and [scope and release proof](mvp-scope.md)
- [Library code and test review](library-code-quality.md)
- [Consumer contracts and compiler prerequisites](consumer-contracts.md)
