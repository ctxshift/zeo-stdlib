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

The 0.3.1 consumer gate remains open. The pinned wasi-sdk 34 command startup
object exports `wasi:cli/run@0.3.0`, so an exact 0.3.1 command cannot yet pass.
The compiler's official 0.3.1 WIT packages resolve offline, but they do not
change that startup export. A compatible SDK/sysroot and two-host command and
service runs are required before this document can certify 0.3.1.
