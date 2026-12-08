---
status: accepted
---

# Package boundaries for `zeo-core`, `zeo-std`, `zeo-http`, and ecosystem libraries

Establish an explicit four-tier boundary model, a five-question placement test, and anti-bloat guardrails governing what belongs in `zeo-core`, `zeo-std`, `zeo-http` / official protocol packages, and separate ecosystem packages.

## Context

[ADR-0001](0001-separate-freestanding-core-and-hosted-std.md) separated freestanding `zeo-core` from hosted `zeo-std`, and [ADR-0015](0015-put-full-outbound-http-in-a-separate-package.md) placed the outbound HTTP client in `zeo-http` so console and file programs never inherit `libcurl` or TLS dependencies. Subsequent ADRs fixed explicit allocation ([ADR-0004](0004-make-library-allocation-explicit.md), [ADR-0016](0016-make-owned-data-explicit-in-core.md)), an application-owned `libuv` reactor ([ADR-0018](0018-prove-libuv-as-the-default-loop-backend.md)), explicit streaming I/O ([ADR-0019](0019-expose-streaming-io-and-consuming-close.md)), and freestanding formatting writers ([ADR-0021](0021-explicit-formatting-writers-and-buffered-console-output.md)), while [the MVP scope](../mvp-scope.md) intentionally kept heavyweight features out of the first release.

Now that larger applications exist outside `zeo-stdlib`—including the `typhon-zeo` BEAM runtime, `zeo-kernel` guest daemons (`desktopd`, `wayland_demo`), `zeo-projects` experiments (`async-web-server`, `wasi-toolbox`, `c-xxhash-probe`), and compiler C/C++ interop examples—two opposite pressures appear:

1. **Missing standard building blocks:** unrelated programs independently hand-roll integer/radix parsing, hex encoding, ASCII character predicates, byte substring searches, IPv4 parsing, `SliceMut` boilerplate workarounds, POSIX subprocess spawning, and HTTP/1.1 framing.
2. **Bloat risk from subsystem accretion:** those same projects contain large, specialized, or dependency-heavy code (SHA/HMAC/ChaCha20 crypto, `zlib`/`lz4`, custom `dlopen` ABI bridges, PTY ioctls, custom raw pollers, CLI flag parsers, BEAM/Wayland codecs) that should not silently turn `zeo-core` or `zeo-std` into an unbounded monolith.

A written boundary policy prevents repeating useful low-level primitives in every project while keeping `zeo-core` tiny and freestanding and `zeo-std` lean and portable.

## Decision

Classify all Zeo library functionality into four explicit tiers and apply the five-question litmus test below before promoting any capability into an official package.

### Four-tier package model

#### 1. `zeo-core` — Freestanding foundation

- **Includes:**
  - Pure-Zeo primitives requiring **zero OS, zero heap, zero scheduler, and zero `extern C`** (verifiable import-free on `wasm32-freestanding` and `wasm64-freestanding` with `--backend direct-wasm`).
  - Cross-package **vocabulary types and interfaces** so unrelated libraries compose without glue wrappers: `Text`, `Duration`, formatting `Writer`/`Display`/`BufWriter`, explicit-allocator containers (`ByteBuffer`, `StringBuilder`, `Vec<T>`, `Deque<T>`, `HashMap<K, V>`), `Hash`/`Hasher`, and network address value types (`Ipv4Addr`, `Ipv6Addr`, `IpAddr`, `SocketAddr`).
  - Fundamental data operations (`core.ascii`, `core.bytes`, `core.bits`, `core.binary`, `core.ring`, `core.text`, slice sorting/binary search) and small, RFC-stable, policy-free caller-storage codecs (`core.decimal` including radix `2..=36`, `core.hex`, `core.base64` strictly scoped to RFC 4648 Standard `+`/`/` and URL-safe `-`/`_` with explicit padded/unpadded modes, `core.utf16` RFC 2781 UTF-8/UTF-16LE conversion, `core.path`, `core.url`, and compact/streaming `core.json` with zero-allocation `core.json.Writer`).
- **Excludes:**
  - OS syscalls, ambient global allocators, clocks/entropy, or third-party C dependencies (existing `core.decimal` Ryu C float sources remain a temporary tracked exception under [ADR-0013](0013-format-numbers-into-caller-storage.md) until pure-Zeo shortest-decimal conversion lands).
  - Non-RFC-4648 encoding variants (MIME line-wrapping, Base32, Base58, Bech32), cryptographic suites, compression algorithms, regular expressions, opinionated DSLs, or large locale/Unicode normalization/timezone tables.

#### 2. `zeo-std` — Hosted OS and runtime primitives

- **Includes:**
  - Thin, ownership-checked seams over host OS capabilities and WASI 0.3 worlds: explicit `HeapAllocator`, `console` (`stdout`/`stderr`/`stdin`), streaming `file`/filesystem operations including cross-platform read-only `map_read` (returning typed `Unsupported` on WASI), `process` (arguments, env, cwd, `current_exe`, exit status, and portable subprocess `Command`/`Child` spawning), `thread` primitives (`current_id`, `available_parallelism`), wall/monotonic clocks, timers, application-owned `reactor` + cross-thread `Waker`, `tcp`, `udp`, `dns`, OS `random`, graceful shutdown `signal` hooks, and hosted `testing` fixtures.
  - Explicit platform-specific escape-hatch modules (`std.unix`, future `std.windows`) that are clearly namespaced and return typed `Unsupported` errors on non-matching targets.
  - Native C dependencies restricted to **OS system libraries and the single pinned default loop (`libuv`)** plus WASI 0.3 shims.
- **Excludes:**
  - Bundling heavy third-party C stacks (`libcurl`, OpenSSL/mbedTLS, `zlib`, `sqlite`, `lz4`).
  - Application protocols (HTTP, WebSocket, SQL, gRPC) or opinionated frameworks (CLI flag parsers, loggers, router DSLs).
  - Unsafe dynamic module loaders (`dlopen`/`LoadLibrary`), specialized terminal PTY harnesses, or custom raw pollers (`epoll`/`kqueue`/`WSAPoll`) that duplicate the `libuv` reactor for runtime-specific loops.

#### 3. Official protocol and heavy-native packages (`zeo-http`, `zeo-http-server`, `zeo-http-service`, optional `zeo-http-types`)

- **Includes:**
  - Widely used standard protocols or platform bindings kept separate by dependency profile and role: `zeo-http` (libcurl-backed outbound client), `zeo-http-server` (pure-Zeo hosted HTTP/1.1 server built over `std.tcp` + `core.ip` so servers never inherit `libcurl`/OpenSSL), `zeo-http-service` (WASI 0.3 incoming HTTP world adapter), and an optional tiny pure-Zeo `zeo-http-types` package sharing request/response/header vocabulary and an incremental HTTP/1.1 parser across all three.
  - Released, locked, and tested across hosts with the same engineering rigor as `zeo-core` and `zeo-std`.
- **Excludes:**
  - Small pure value types (`core.url`, `core.ip`) or raw transport primitives (`std.tcp`, `std.udp`, `std.dns`), which belong in Tier 1/Tier 2 so multiple protocol packages share one vocabulary.
  - Opinionated web frameworks, ORMs, or middleware suites.

#### 4. Ecosystem packages (separate repositories / independent versions)

- **Includes:**
  - **Cryptography & security-sensitive primitives (`zeo-crypto`):** digests, MACs, AEAD ciphers, CSPRNG streams, key derivation (high audit/security-advisory churn; independent patch cadence).
  - **Compression & database/FFI bindings (`zeo-zlib`, `zeo-lz4`, `zeo-sqlite`, etc.):** codecs and C library wrappers with substantial native sources or tables.
  - **Opinionated developer-ergonomics crates (`zeo-cli`, `zeo-log`, `zeo-ws`, `zeo-regex`):** spaces where multiple valid API styles exist (derive/builder/manual CLI flags, leveled/structured logging).
  - **Large data tables & niche OS/runtime tooling (`zeo-unicode-norm`, `zeo-tzdata`, `zeo-dlopen`, `zeo-pty`, `zeo-poll`):** capabilities needed by specific systems projects (language VMs, terminal multiplexers, custom event loops) rather than general hosted apps.
  - **Domain wire formats:** application-local formats (`BEAM ETF`, `Wayland` wire codecs) stay in their own packages/applications.

### Five-question litmus test

Before adding a module or API to `zeo-core` or `zeo-std`, it must pass all five questions:

1. **Vocabulary & interop test:** Do unrelated packages need this type or interface to talk to each other (`Writer`, `Display`, `IpAddr`/`SocketAddr`, `Text`, `Duration`)?
2. **Transitive cost & native-dependency test:** Can we add it without pulling a new C dependency, OS requirement, or large lookup table into non-using consumers?
3. **Policy & security-churn test:** Is the contract objective/RFC-fixed rather than opinionated framework design or high-churn cryptography?
4. **Freestanding & WASI parity test:** For `zeo-core`, does it pass import-free freestanding `direct-wasm` verification? For `zeo-std`, is its WASI 0.3 contract (`supported` or typed `Unsupported`) explicitly specified and tested?
5. **Rule of Two+ evidence test:** Have at least **two unrelated Zeo projects** independently written (or tripped on edge cases in) this primitive, rather than one specialized project?

## Guardrails Against Standard-Library Bloat

- **Freestanding gate in CI:** Every change to `zeo-core` must keep freestanding modules passing `scripts/verify-freestanding-core.py` (no accidental OS, allocator, or `extern C` leakage).
- **Single-loop native gate in `zeo-std`:** Additions to `zeo-std` may wrap OS APIs or `libuv` (plus WASI 0.3), never new third-party C libraries; new C stacks force a Tier 3 or Tier 4 package.
- **No direct C primitives without caller-storage safety:** `zeo-std` APIs wrapping byte buffers should accept caller `SliceMut` directly (as well as `&mut Buffer` where compatible) so callers do not wrap stack arrays in `FixedAllocator` ceremony.
- **Incubate first, promote second:** Uncertain abstractions start as standalone Tier 4 packages or project modules and only enter `zeo-core`/`zeo-std` after proven demand across multiple consumers.

## Consequences

- **Positive:** Gives contributors an objective checklist separating high-leverage standard gaps (`core.fmt`, `core.bytes`/`ascii` completion, `core.decimal` typed integer parsers, `core.hex`, `core.ip`, `std.process` subprocesses, `SliceMut` I/O overloads) from bloat candidates (`crypto`, `zlib`, `cli`, `dlopen`, `pty`, `pollset`).
- **Negative / trade-offs:** Some capabilities shared by systems projects (like SHA-256, zlib, CLI parsing, and logging) live in separate packages rather than shipping inside a monolithic `std`, making package discovery and registry curation more important as the ecosystem grows.

## Ratified Decisions & Staging

Detailed evidence from the project audit and the prioritized three-wave implementation roadmap live in [library-boundaries-and-roadmap.md](../library-boundaries-and-roadmap.md). Three boundary decisions were explicitly ratified:

1. **Include RFC 4648 `core.base64` in `zeo-core`:** `core.base64` ships in `zeo-core` alongside `core.hex`, strictly limited to RFC 4648 Standard (`+`/`/`) and URL-safe (`-`/`_`) alphabets with explicit padded/unpadded modes. MIME line-wrapping, Base32, Base58, and Bech32 stay out in ecosystem packages.
2. **Keep `zeo-http-server` separate from `zeo-http`:** hosted HTTP/1.1 serving (`zeo-http-server` over `std.tcp` + `core.ip`) stays decoupled from `zeo-http`'s pinned `libcurl`/OpenSSL client dependencies (sibling to `zeo-http-service` for WASI 0.3), sharing an optional tiny pure-Zeo `zeo-http-types` package for common message types and incremental HTTP/1.1 parsing.
3. **Stage Wave 1 ahead of Wave 2:** high-ROI freestanding/ergonomic work (`core.fmt` + `std.console.Writer`, `core.bytes`/`core.ascii` completion, typed & radix `core.decimal` parsers, `core.hex`/`core.base64`, freestanding `core.json.Writer`, `core.utf16`, and `SliceMut` I/O overloads) ships in Wave 1 before cross-OS `std.process` subprocesses, `std.console` `stdin`, `std.thread`, and `std.signal` in Wave 2.
