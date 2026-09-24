# Zeo standard library workspace

This repository is an independent Zeo source-package workspace. `packages/core`
is reserved for portable code that needs no OS, heap, or scheduler. `packages/std`
depends on core and provides hosted console output. The first public modules are
[`ascii` and `bytes`](docs/core-api.md). They perform useful, allocation-free
work and replace the package wiring probes.

Use an installed `zeo` executable and a C11 toolchain. On Windows, configure
installed x64 MSVC tools once in an ordinary PowerShell session:

```powershell
Invoke-Expression (& zeo env powershell)
```

From this directory, run the package and consumer checks:

```text
zeo check packages/core/package.toml
zeo test packages/core/package.toml --profile iteration
zeo lock packages/std/package.toml
zeo check packages/std/package.toml --locked
zeo test packages/std/package.toml --profile iteration --locked
zeo lock tests/consumer/package.toml
zeo check tests/consumer/package.toml --locked
zeo test tests/consumer/package.toml --profile iteration --locked
zeo run tests/consumer/package.toml --target app --profile iteration --locked
zeo build tests/consumer/package.toml -o tests/consumer/build/app.exe --target app --profile iteration --locked
```

The consumer depends on `std` only through `package.toml`; `std` depends on
`core`. Its build outputs stay under `tests/consumer/build/`. No command uses a
compiler-repository script or imports compiler implementation code. The public
`std.console` module provides `print`, `println`, `eprint`, and `eprintln` for
UTF-8 Text. Output uses fixed local storage and reports native write errors.
File interfaces remain planned.

The [MVP specification](docs/mvp-spec.md) defines the developer stories,
implementation decisions, and release tests. The [scope and release proof](docs/mvp-scope.md)
summarize the planned Core, hosted, and HTTP packages and staged preview path.
The [consumer contracts](docs/consumer-contracts.md) show the current public
package examples and reproducible compiler gaps.
