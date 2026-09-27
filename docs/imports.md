# Importing Core, std, and HTTP

Zeo package names come from `package.toml`; source names require an explicit
`use`. Hosted `std` depends on portable `core`, but that transitive dependency
does not make `core` directly importable by an application. Add `core` directly
when using its modules. Core itself has no hosted `std` dependency.

| Need | `package.toml` dependency | Source import and call |
| --- | --- | --- |
| Decimal parsing and formatting | `core = { registry = "zeo", package = "zeo-core", version = "0.2.2" }` | `use core.decimal as decimal; decimal.parse_f64("1.25")` |
| Files | `std = { registry = "zeo", package = "zeo-std", version = "0.2.2" }` | `use std; std.file.open(path, std.file.Mode.Read)` |
| Clocks | same `std` dependency | `use std; std.time.utc_now()` |
| Tasks | same `std` dependency | `use std; std.task.start(...)` |
| HTTP client | `http = { path = "../../packages/http" }` in the WASI checkout consumer | `use http.client as client; client.begin(...)` |

These calls are exercised by locked, independent consumers:
[Core decimal](../tests/wasi-core-consumer/src/app/main.zeo),
[hosted file/time/task](../tests/wasi-std-consumer/src/app/main.zeo), and
[HTTP client](../tests/wasi-http-command-consumer/src/app/main.zeo).
The relative HTTP path above is specific to the linked consumer; adjust it for
your project. HTTP 0.2.0 can be fetched for native host projects with
`http = { registry = "zeo", package = "zeo-http", version = "0.2.0" }`.
That release is host-only; its WASI backend is currently available from the
source checkout. The WASI HTTP consumer selects the
`zeo:http/command@0.3.1` world with `wit-bindings = "native"` and provides
`export C fn http_command_main() -> i32` in Zeo. The HTTP package supplies the
WIT callback, so the application has no C source.

After adding or changing a dependency, run `zeo fetch` to download packages
and refresh `package.lock`. Commit both the manifest and lockfile. Then run
`zeo check --locked` and `zeo build --locked` from the project directory.
For path dependencies in this repository, use `zeo lock` before the locked check.
