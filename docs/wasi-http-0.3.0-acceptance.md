# WASI 0.3.0 HTTP acceptance

The locked outbound and service consumers passed on Windows x64 and WSL Linux
x64 in both `iteration` and `shipping` profiles on 2026-09-26. The consumers
use local path dependencies; their exact package identities are in
[`tests/wasi-http-consumer/package.lock`](../tests/wasi-http-consumer/package.lock)
and
[`tests/wasi-http-service-consumer/package.lock`](../tests/wasi-http-service-consumer/package.lock).

| Identity | Selected value |
| --- | --- |
| Zeo compiler | 0.2.0 |
| Core / std / HTTP client / HTTP service | 0.2.1 / 0.2.1 / 0.2.0 / 0.1.0 |
| WIT | `wasi:http/*@0.3.0`, archive SHA-256 `596182ecd79311c8d010389b78b0253d54bee596254002df504ea5cf0124b894` |
| Windows / WSL SDK | wasi-sdk 34.0, clang 23.1.0-rc3 / clang 23.1.0-wasi-sdk |
| Linker | wasm-component-ld 0.5.30 |
| Runtime | Wasmtime 49.0.1 |
| Validator / bindings | wasm-tools 1.259.0 / wit-bindgen-cli 0.62.0 |

For each host and each profile, run:

```text
python scripts/verify-wasi-http.py --zeo PATH_TO_ZEO --profile iteration
python scripts/verify-wasi-http-error.py --zeo PATH_TO_ZEO --profile iteration
python scripts/verify-wasi-http-service.py --zeo PATH_TO_ZEO --profile iteration
```

Repeat with `--profile shipping`. All twelve runs passed. The outbound test
checks verified HTTPS GET, 16 KB streamed POST echo, response EOF, early close,
header validation, unsupported policy errors, and the denied/granted outbound
capability. The local broken-body fixture verifies five delivered bytes followed
by an observable terminal error. The service test checks streamed 128 KB POST
and response bodies, 24 concurrent requests, request and response disconnects,
and the missing outbound client import. `zeo component inspect` confirms the
client import and handler export for their selected 0.3.0 worlds. The client
echo test requires internet; the service and broken-body tests run locally.

`zeo doctor wasm` on both hosts identified the tool versions above. The WSL
installation was managed; Windows used a selected system toolchain override.
The service package depends on Core and imports no filesystem or outbound HTTP
client interface. The outbound package uses WASI HTTP rather than linked
libcurl. This record certifies 0.3.0 HTTP behavior; the broader WASI library
epic also tracks the separate 0.3.1 gate.

The linked path lockfiles were subsequently refreshed for the version-only
Core/std 0.2.2 preview. The full HTTP runs above used 0.2.1; both refreshed
HTTP consumer lockfiles typechecked on Windows and WSL after the version move.
