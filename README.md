# Zeo standard library

This repository provides source packages for Zeo applications. **Core**
provides portable data operations, **Std** adds host services, and **HTTP**
adds an opt-in client. Applications declare the packages they use in
`package.toml` and import modules explicitly in source.

## Core

`zeo-core` provides reusable operations for libraries, applications, and
freestanding programs. It has no dependency on Std.

- Work with UTF-8 text, ASCII, byte slices, and UTF-16.
- Parse integers in different bases, format values, and read or write binary
  data with explicit byte order.
- Parse and write JSON, encode and decode Base64 and hexadecimal, and work
  with paths, URLs, and time values.
- Store and assemble data with buffers, rings, vectors, and string builders.

The API reference describes storage and ownership, and lists which modules
support freestanding Wasm. [Core API](docs/core-api.md) and
[formatting API](docs/fmt-api.md).

## Std

`zeo-std` builds on Core for native applications and WASI Preview 3
components. Available operations depend on the target.

- Read stdin, write to stdout and stderr, and format output.
- Stream files, inspect metadata, manage directories, and map files where
  supported.
- Read arguments and environment variables, launch and wait for native
  subprocesses, and query host thread information.
- Use clocks, secure random bytes, asynchronous DNS, TCP, and UDP.
- Drive asynchronous tasks with a reactor that supports timers, cancellation,
  and target-specific wake and shutdown events.
- Work with Unix file descriptors and pass them over local sockets.

See examples and target support in the [consumer contracts](docs/consumer-contracts.md),
[Unix interop guide](docs/unix-interop.md), and [WASI backend guide](docs/wasi-backends.md).

## HTTP

`zeo-http` depends on Std and provides an outbound client in `http.client`.
It streams request and response bodies through caller-provided buffers and
returns typed errors. The native backend supports HTTPS with certificate
verification, HTTP/1.1 and HTTP/2, and options for redirects, proxies, and
response decompression. The WASI Preview 3 backend uses the host HTTP
capability. [HTTP package guide](packages/http/README.md).

For incoming HTTP in a WASI component, `zeo-http-service` provides an owned
request and response exchange with streaming bodies.
[WASI HTTP service guide](packages/http-service/README.md).

## Use the packages

To use this checkout with a current Zeo compiler, add a path dependency. For
example, place this `package.toml` in an application directory next to
`zeo-stdlib`:

```toml
manifest-version = 1

[package]
name = "hello"
version = "0.1.0"
source-root = "src"

[dependencies]
std = { path = "../zeo-stdlib/packages/std" }

[targets.app]
kind = "executable"
root-module = "app"
```

Save this as `src/app/main.zeo`:

```zeo
use std.console;

fn main() -> i32 {
    match console.println("Hello from Zeo") {
        Result.Ok => { return 0; }
        Result.Err(_) => { return 1; }
    }
}
```

Run `zeo lock` and then `zeo run --locked` from the application directory.
Commit `package.lock` to record the dependency resolution. Add a direct
dependency on Core to import `core` modules, or add HTTP to use its client.
[Dependency and import guide](docs/imports.md).

## Contributing

See the [contributor guide](docs/contributing.md) for toolchain setup, package
tests, and release verification.
