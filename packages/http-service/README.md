# WASI HTTP service

`zeo-http-service` provides an owned `service.Exchange` for
`wasi:http/service@0.3.0`. It has no hosted HTTP or libcurl dependency. Its
native adapter owns the WIT request, response, streams, terminal futures, and
handler callback; the public Zeo module uses portable Core buffers.

A component target selects `world = "wasi:http/service@0.3.0"` and
`wit-bindings = "native"`. Export `C fn http_service_main(native: RawPointer)
-> i32`, adopt the argument as an `Exchange`, then use `method`, `path`, and
`request_header` before reading the request body. `read_some` returns zero only
after the body and its terminal future complete. Call `header` before `reply`,
then `write_some` and consume the exchange with `finish`. A handler that
returns without replying produces HTTP 500. An early client disconnect is
reported through the stream result; the adapter completes or cancels owned
resources before returning to the host.

[The independent consumer](../../tests/wasi-http-service-consumer/src/app/main.zeo)
shows the full handler. Run `python scripts/verify-wasi-http-service.py --zeo
PATH_TO_ZEO` from the repository root to build it and test GET, POST,
concurrent calls, large bodies, and cancellation. `zeo serve` binds
`127.0.0.1:8080` by default; use `--addr` to change it. The service needs no
outbound network grant.
