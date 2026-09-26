# Independent WASI consumer acceptance

On Windows x64 and WSL Linux x64, a fresh `zeo init --template wasi-command`
project fetched the private Core and std 0.2.2 archives through the default
GitHub Releases path. Both hosts then passed `zeo run --locked`, `zeo test
--locked` (one named guest test), and `zeo build --profile shipping --locked`.
The package versions, source identities, and content hashes are pinned in each
fresh project's `package.lock`; the release archive hashes are in the
[preview release record](releases/0.2.2-wasi-preview.md).

The independent [std consumer](../tests/wasi-std-consumer/package.toml) passed
its guest checks, iteration and shipping builds, and explicit grant/denial
checks on both hosts before the version-only move from Core/std 0.2.1 to
0.2.2. The refreshed locked 0.2.2 consumer then ran on both hosts; the full
grant/denial suite has not been repeated against the renamed version. The
checks used Zeo 0.2.0, wasi-sdk 34.0,
Wasmtime 49.0.1, wasm-tools 1.259.0, and wit-bindgen 0.62.0. It exercises
process inputs, clocks, random bytes, timers and cancellation, preopened files,
file streams and terminal errors, DNS, TCP, and UDP. Its `package.lock` fixes
the local Core/std source identities. Run `python scripts/verify-wasi-std.py
--zeo PATH_TO_ZEO` from either host to repeat these checks.

The separate [HTTP acceptance record](wasi-http-0.3.0-acceptance.md) covers
outbound and service consumers in both profiles, including streamed bodies,
disconnects, cancellation, and the outbound capability gate. Those consumers
use local path packages. The published HTTP 0.2.0 archive does not contain the
WASI backend; publication needs a new package version.

The independent std consumer now selects `wasi:cli/command@0.3.1` for its app,
TCP, and UDP targets. Its complete `verify-wasi-std.py` run passed on Windows
x64 and WSL Linux x64: guest tests, explicit grant and denial checks, and a
shipping build. The run used Zeo's hash-checked SDK 34 command startup patch;
the inspected std component imports and exports exact 0.3.1 interfaces.
An unchanged `wasi:cli/command@0.3.0` command also builds and runs on both
hosts.

The locked [HTTP client](../tests/wasi-http-consumer-031/package.toml) and
[HTTP service](../tests/wasi-http-service-consumer-031/package.toml) consumers
select exact 0.3.1 worlds. On 2026-09-26, Windows x64 and WSL Linux x64 passed
`verify-wasi-http.py`, `verify-wasi-http-error.py`, and
`verify-wasi-http-service.py` with `--version 0.3.1` in both `iteration` and
`shipping` profiles. The same client and service checks passed with
`--version 0.3.0`. They cover locked check/build, outbound grant denial,
streamed upload/download, terminal body errors, 24 concurrent service
requests, disconnects, and cancellation. Run each script from the Chalk
toolchain task (`mise run toolchain -- python PATH_TO_SCRIPT ...`).
The local Core/std/HTTP identities are pinned in the four consumer lockfiles.
The 0.3.1 WIT archive SHA-256 is
`319d0eacc2d7abb8d5ccc44ac0e5c0d1ea0ebd8098ec83569aced46dbf9eb3e8`;
the 0.3.0 identity is in the linked HTTP record. The runs used Zeo 0.2.0,
wasi-sdk 34.0 with Zeo's pinned 0.3.1 startup patch, Wasmtime 49.0.1,
wasm-tools 1.259.0, and wit-bindgen 0.62.0. The client echo check needs
internet; the service and terminal-error checks run locally.
