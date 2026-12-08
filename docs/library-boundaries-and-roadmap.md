# Library boundaries and ecosystem-driven roadmap

This document applies [ADR-0022](adr/0022-package-boundaries-for-core-std-http-and-ecosystem-libraries.md) to real Zeo codebases—`typhon-zeo`, `zeo-kernel`, `zeo-projects`, and the compiler's `examples/`—to separate genuine gaps in `zeo-core` and `zeo-std` from functionality that belongs in separate protocol or ecosystem libraries.

---

## 1. Quick placement matrix

| Tier | Package(s) | Put here when... | Keep out |
| --- | --- | --- | --- |
| **1. Freestanding Core** | `zeo-core` | Pure Zeo; zero OS/heap requirement; compiles import-free on `direct-wasm`; serves as cross-library vocabulary or tiny RFC-fixed primitive. | Syscalls, ambient heap, crypto suites, compression codecs, opinionated DSLs, large tables (`tzdata`, Unicode NFD/NFC). |
| **2. Hosted Standard** | `zeo-std` | Wraps host OS or WASI 0.3 runtime primitives (`console`, `file`, `process`, `time`, `reactor`, `tcp`/`udp`/`dns`, `random`, `signal`, explicit `std.unix`) using only OS APIs or `libuv`. | New third-party C stacks (`libcurl`, OpenSSL, `zlib`, `sqlite`), app protocols (HTTP, WebSocket, SQL), CLI parsers, loggers, `dlopen`, custom raw pollers, PTY harnesses. |
| **3. Official Protocol / Heavy-Native** | `zeo-http`, `zeo-http-server`, `zeo-http-service` (optional `zeo-http-types`) | Standard internet protocols or WASI world adapters with heavy state machines or pinned native C dependencies that CLI/embedded apps must not inherit transitively. | Pure value types belonging in `core` (`core.url`, `core.ip`), raw transport belonging in `std`, opinionated web frameworks. |
| **4. Ecosystem Libraries** | Separate packages (`zeo-crypto`, `zeo-zlib`, `zeo-cli`, etc.) | High security churn, large lookup tables or third-party codecs, competing API ergonomics, niche systems/runtime tooling, or domain-specific wire formats. | Universal vocabulary interfaces that force wrapper conversion between unrelated packages. |

---

## 2. Already solved in Zeo 0.3.2 / current stdlib (adoption lag only)

Several helper functions repeated in existing codebases already have standard implementations in the compiler or recent `zeo-core` / `zeo-std` previews and only need callers updated:

| Helper observed in projects | Existing Zeo / stdlib replacement |
| --- | --- |
| `rotl32`, `rotr32`, `rotr64` (`typhon-zeo/src/crypto/hash.zeo`) | Compiler `core.num.rotate_left`, `rotate_right` (plus `leading_zeros`, `trailing_zeros`, `count_ones`, `swap_bytes`) |
| `read_be32`, `read_le32`, `write_be32_*`, `write_be64_*` (`typhon-zeo/src/crypto/hash.zeo`, `mac.zeo`) | [core.binary](../packages/core/src/binary/binary.zeo) (`read_*_le`/`be`, `write_*_le`/`be`, `Reader`, `Writer`—already adopted in `zeo-kernel/guest/src/wayland_demo/main.zeo`) |
| `align_up` power-of-two rounding (`typhon-zeo/src/beam/loader.zeo`, `port_table.zeo`) | [core.bits](../packages/core/src/bits/bits.zeo) (`align_up_*`, `align_down_*`, `is_power_of_two_*`, `BitSet64`) |
| `typhon_host_random_bytes` (`typhon-zeo/src/port/port_table.zeo`) | [std.random](../packages/std/src/random/random.zeo) |
| Compiler heap `HashMap<K, V>` | Compiler `std.map` intrinsic (for explicit-allocator `core` maps, see §3.6) |

---

## 3. Genuine gaps belonging in `zeo-core`

Each item below is pure Zeo, freestanding-safe (zero `extern C`, zero implicit heap), and appeared independently across multiple projects:

### 3.1 `core.fmt` formatting writers and `Display`
- **Status:** Specced in [ADR-0021](adr/0021-explicit-formatting-writers-and-buffered-console-output.md) and [fmt-api.md](fmt-api.md).
- **Evidence:** Repeated `print_text`/`print_i32` in playground examples (`zeo-kernel/bringup/workspace/examples/`), hand-written backward digit loop `write_i64_stdout` in `typhon-zeo/src/cli/main.zeo`, arbitrary-base formatter `int_to_Wait_bytes` (`2..=36`) and `append_str_bytes`/`append_int_bytes` in `typhon-zeo/src/nif/dispatch.zeo`, and `show_count` in `zeo-projects/wasi-toolbox/src/app/main.zeo`.

### 3.2 Complete `core.bytes` and `core.ascii`
- **Status:** Available in [core.bytes](../packages/core/src/bytes/bytes.zeo) and [core.ascii](../packages/core/src/ascii/ascii.zeo), with hosted forwarding through `std.bytes` and `std.ascii`. See the [public API contracts](core-api.md#ascii-and-bytes).
- **Evidence:**
  - `ends_with_beam` and `is_*_flag` comparisons in `typhon-zeo/src/cli/main.zeo`
  - Manual `\r\n\r\n` scan `headers_complete` in `zeo-projects/async-web-server/src/app/main.zeo`
  - Constant-time byte comparison `constant_time_eq` in `typhon-zeo/src/crypto/mac.zeo`
  - `skip_spaces` and `hex_nibble` in `zeo-kernel/guest/src/desktopd/main.zeo`
  - `cstr_eq` / `cstr_starts_with` in `desktopd/main.zeo` and `wayland_demo/main.zeo`
- **Scope:**
  - `core.bytes`: `ends_with`, `compare`, `find`, `find_byte`, `rfind_byte`, `trim_start`, `constant_time_equal`, `index_of_any` (mirroring `core.text` on raw byte slices).
  - `core.ascii`: `is_hex_digit`, `is_alpha`, `is_alphanumeric`, `is_whitespace`, `is_control`, `to_upper`, `equal_ignore_ascii_case`, `hex_nibble`.

### 3.3 Width-checked and radix integer parsing (`core.decimal` / `core.fmt`)
- **Gap:** [core.decimal](../packages/core/src/decimal/decimal.zeo) only provides full-text `parse_u128` / `parse_i128` (`u128`/`i128` return types force callers to write range checks and overflow-prone accumulators themselves).
- **Evidence:**
  - `parse_i64` (contains unchecked `-acc` and unchecked multiply overflow!) and `parse_u32_range` in `typhon-zeo/src/cli/main.zeo`
  - `parse_port` in `zeo-projects/async-web-server/src/app/main.zeo`
  - `parse_u32` (caps arbitrarily at `400000000`) in `zeo-kernel/guest/src/desktopd/main.zeo`
  - `parse_binary_int_base` in `typhon-zeo/src/nif/dispatch.zeo`
- **Scope:** Typed checked `parse_u8`..`parse_u64`/`usize`, `parse_i8`..`parse_i64`/`isize`, `parse_hex_u64`, `parse_u64_radix` / `parse_i64_radix` (`2..=36`), plus slice/prefix-cursor variants (accepting `Slice` or `Text` with clear overflow/empty/invalid-digit/invalid-radix errors) paired with `core.fmt` radix writers (`write_u64_radix` / `write_i64_radix`).

### 3.4 Caller-storage `core.hex` and `core.base64`
- **Gap:** Every project writes its own nibble table and encoder/decoder loop.
- **Evidence:**
  - Inline 16-byte hex encoder `show_run_id` in `zeo-projects/wasi-toolbox/src/app/main.zeo`
  - `hex_nibble` / `hex_char` / `decode_hex` in `zeo-kernel/guest/src/desktopd/main.zeo`
  - `base64_encode` (hardcoded to `[u8; 256]`) in `typhon-zeo/src/crypto/mac.zeo`
- **Scope:**
  - `core.hex`: lowercase/uppercase encode and case-insensitive decode into caller `SliceMut`, plus `encoded_len` / `decoded_len`.
  - `core.base64` *(ratified in `zeo-core` per [ADR-0022](adr/0022-package-boundaries-for-core-std-http-and-ecosystem-libraries.md))*: strictly RFC 4648 Standard (`+`/`/`) and URL-safe (`-`/`_`) encode/decode into caller `SliceMut` with explicit padded/unpadded modes (MIME line-wrapping, Base32, Base58, and Bech32 stay out).

### 3.5 Freestanding network address value types (`core.ip`)
- **Gap:** [std.tcp](../packages/std/src/tcp/tcp.zeo) currently exposes raw `host: Text, port: u16`; projects manually parse dotted-quad IPv4 strings and `host:port` endpoints.
- **Evidence:**
  - `parse_ipv4_be` and `parse_dist_listen` (`[ip:]port`) in `typhon-zeo/src/cli/main.zeo`
  - `parse_port` in `zeo-projects/async-web-server/src/app/main.zeo`
  - Shared `IpAddr`/`SocketAddr` vocabulary needed across `std.tcp`, `std.udp`, `std.dns`, `zeo-http`, and WASI network bindings.
- **Scope:** Pure-Zeo `Ipv4Addr`, `Ipv6Addr`, `IpAddr`, `SocketAddr` value types with zero-allocation RFC text parse/format (integrating cleanly with `core.fmt.Display` and future typed overloads in `std.tcp` / `std.udp`).

### 3.6 Explicit-allocator collection essentials & slice algorithms
- **Gap:** [core.vector](../packages/core/src/vector/vector.zeo) lacks everyday operations (`clear`, `swap_remove`, `as_slice`, `as_slice_mut`, `extend_from_slice`), forcing consumers like `typhon-zeo/src/atom/atom_table.zeo` to reimplement `vec_push` directly on `VectorStorage<T>`. There are also no standard freestanding `sort`/`binary_search` helpers, ring deque (`Deque<T>`), priority queue (`BinaryHeap<T>`), or explicit-allocator `HashMap<K, V>`.
- **Evidence:**
  - Hand-rolled fixed timer heap/queue in `typhon-zeo/src/timer/timer_wheel.zeo`
  - Two separate open-addressing hash tables (`atom_table.zeo`, `ets_table.zeo`) using manual FNV-1a and bit-mixing over raw `VectorStorage`
  - Manual insertion/quicksort patterns across BEAM literal pools and timer wheels.
- **Scope:** Complete `core.vector.Vec<T>` methods, add slice `sort`/`binary_search` (over `T: Ord`), explicit-allocator `Deque<T>` and `BinaryHeap<T>`, and a minimal `Hash`/`Hasher` interface + explicit-allocator `core.map.HashMap<K, V>` (separate from compiler-magic ambient `std.map`).

### 3.7 Zero-allocation streaming JSON writer (`core.json.Writer`)
- **Gap:** `core.json` today only serializes an allocated `json.Value` DOM tree backed by an explicit allocator, which also excludes it from freestanding `direct-wasm` builds.
- **Evidence:** `rt_json_encode_term` in `typhon-zeo/src/vm/runtime.zeo` and JSON output in `typhon-zeo/src/wasm_phoenix/mod.zeo` hand-roll a streaming JSON encoder directly into `SliceMut` to avoid DOM tree allocation.
- **Scope:** Pure-Zeo `core.json.Writer` over `SliceMut` / `core.fmt.BufWriter` (with key/string escaping, primitive/number emission, comma/nesting state tracking, and zero allocator dependency) usable on both hosted and freestanding `direct-wasm` targets.

### 3.8 Minimal UTF-8 ↔ UTF-16LE codec (`core.utf16`)
- **Gap:** Projects calling Windows Win32 wide-string APIs or JS/Wasm bridges must manually transcode UTF-8 to UTF-16LE code units.
- **Evidence:** `write_utf16le_ascii` in `typhon-zeo/src/port/port_table.zeo`.
- **Scope:** Small, pure-Zeo RFC 2781 UTF-8 ↔ UTF-16LE caller-storage conversion helpers (with explicit surrogate handling and capacity checks; no Unicode normalization or case-folding tables).

---

## 4. Genuine gaps belonging in `zeo-std`

### 4.1 `SliceMut`-accepting overloads across I/O, process, and random APIs
- **Gap:** [std.random.fill](../packages/std/src/random/random.zeo), [std.process.argument](../packages/std/src/process/process.zeo) / `environment` / `current_directory`, [std.file.read_some](../packages/std/src/file/file.zeo) / `read_exact` / `next_entry` only accept `&mut Buffer` (requiring callers with a stack `[u8; N]` array to set up `FixedAllocator` + `allocate_or_panic` + two `defer`s—repeated verbatim in `show_count`, `show_label`, `show_utc`, `show_run_id`, and `digest` inside `zeo-projects/wasi-toolbox/src/app/main.zeo`), even while `std.file.write_some` already accepts `Slice`.
- **Scope:** Add `*_slice` / `*_into` helpers accepting `SliceMut` directly (`random.fill_slice`, `process.argument_slice`, `environment_slice`, `current_directory_slice`, `file.read_some_slice`, `read_exact_slice`, `next_entry_slice`).

### 4.2 Buffered `std.console.Writer` and `stdin` input
- **Gap:** Covered for output in [ADR-0021](adr/0021-explicit-formatting-writers-and-buffered-console-output.md); meanwhile `std.console` has no `stdin` reading (`read_some` / `read_line` into caller storage) for interactive CLI tools and pipes.

### 4.3 Subprocess management (`std.process` `Command` / `Child`)
- **Gap:** [std.process](../packages/std/src/process/process.zeo) handles `argument*`, `environment`, and `current_directory`, but has no portable child-process spawning API.
- **Evidence:** `zeo-kernel/guest/src/desktopd/main.zeo` binds ~15 raw POSIX `extern C` functions (`fork`, `execve`, `waitpid`, `kill`, `dup2`, `chdir`, `setsid`) to spawn and manage child processes, and CLI/build tools routinely need cross-platform child execution with piped/null/inherited stdio.
- **Scope:** Owned `Child` resource with explicit stdio configuration, `spawn`, `wait`, `try_wait`, `kill`, `status`/`id`, backed by `uv_process_t` on host and returning typed `Unsupported` on WASI 0.3.

### 4.4 Missing file-handle and Unix primitives
- **`std.file`:**
  - `File.metadata()` (`fstat`) / remaining-byte query on an open handle (manually C-shimmed as `typhon_file_remaining` in `typhon-zeo/src/port/guest_files.c`)—note the existing `file.metadata(path)` only works by path.
  - `File.set_len(size)` (`ftruncate`, manually `extern C`-bound in `zeo-kernel/guest/src/wayland_demo/main.zeo`).
  - `create_directory_all(path)` recursive directory helper.
  - Cross-platform read-only file mapping `std.file.map_read` (currently only reachable via the compiler's `std.fs.mmap_read` intrinsic, used in `typhon-zeo/src/cli/main.zeo` for reading bundled binaries), returning typed `Unsupported` on WASI.
- **`std.unix`:**
  - `set_nonblocking(fd, bool)` (manually built via raw `fcntl(F_GETFL`/`F_SETFL)` in `desktopd/main.zeo`).
  - Anonymous shared memory / `memfd` helper + `chmod` (manually `extern C`-bound in `wayland_demo/main.zeo` and `desktopd/main.zeo`).

### 4.5 Graceful shutdown signals and cross-thread reactor wakeup
- **`std.reactor` `Waker`:** `uv_async_t` wrapper letting background `std.cpu` / OS worker threads wake a sleeping `reactor.Loop` safely (needed by multi-threaded servers and VM runtimes like `typhon-zeo`).
- **`std.signal`:** bounded Ctrl-C / `SIGINT`/`SIGTERM` cancellation integration feeding `CancelSource` so `async-web-server`-style daemons can shut down cleanly (`desktopd` currently drops down to raw `extern C fn signal(...)`).

### 4.6 `std.thread` and host system/process wrappers
- **`std.thread.current_id() -> u64`:** `typhon-zeo` had to write `typhon_current_thread_id()` in C across Windows, Linux, and macOS (`typhon-zeo/src/port/pollset.c` and `port_table.zeo`) because neither `std` nor the compiler exposes OS thread IDs.
- **`std.thread.available_parallelism()` and `std.process.current_exe`:** `typhon-zeo` (`port_table.zeo` `cpu_count`, `cli/main.zeo` `std.os.current_exe`) relies on compiler-internal intrinsics (`std.os.cpu_count`, `std.os.current_exe`) instead of public `zeo-std` contracts. Exposing them in `std.thread` / `std.process` gives portable typed signatures and clean WASI contracts.

---

## 5. `zeo-http` and official protocol packages

- **Keep outbound HTTP/1.1 + HTTP/2 + TLS in [zeo-http](../packages/http/package.toml)** and WASI incoming HTTP service bindings in [zeo-http-service](../packages/http-service/package.toml) per [ADR-0015](adr/0015-put-full-outbound-http-in-a-separate-package.md).
- **Separate native hosted HTTP/1.1 server (`zeo-http-server`) + optional pure-Zeo `zeo-http-types`:** Both `typhon-zeo/src/vm/runtime.zeo` (`http_bin` / `httph_bin` incremental parser) and `zeo-projects/async-web-server/src/app/main.zeo` independently hand-parse HTTP/1.1 request lines, `\r\n\r\n` framing, keep-alive, and headers over raw TCP sockets. Ratified per [ADR-0022](adr/0022-package-boundaries-for-core-std-http-and-ecosystem-libraries.md): hosted HTTP/1.1 serving belongs in a standalone pure-Zeo `zeo-http-server` package (never inside `zeo-std`, and never forcing servers to link `zeo-http`'s `libcurl`/OpenSSL stack), with an optional tiny pure-Zeo `zeo-http-types` package for shared request/response/header vocabulary and incremental HTTP/1.1 parsing.

---

## 6. Explicit non-goals — separate ecosystem libraries

Functionality observed in real Zeo codebases that **should not** enter `zeo-core` or `zeo-std` under [ADR-0022](adr/0022-package-boundaries-for-core-std-http-and-ecosystem-libraries.md):

| Observed code / capability | Where observed | Recommended home | Primary exclusion reason |
| --- | --- | --- | --- |
| SHA-1, SHA-256, SHA-512, MD5, HMAC, ChaCha20-Poly1305 | `typhon-zeo/src/crypto/hash.zeo`, `mac.zeo` | `zeo-crypto` | High security-audit churn, constant-time/side-channel evolution, independent release cadence. |
| `zlib` / `deflate` / `gzip` / `lz4` compression | `typhon-zeo/src/port/compression.c` (`vendor/zlib`), pure-Zeo inflate in `typhon-zeo/src/beam/zlib.zeo`, `zeo/examples/c-lz4` | `zeo-zlib` / `zeo-lz4` (`beam/zlib.zeo` is a natural seed for freestanding inflate) | Heavy third-party C stacks and/or large Huffman/codec state tables. |
| CRC32, xxHash, specialized non-crypto hashes | `zeo/examples/zeo-lib-from-c`, `zeo-projects/c-xxhash-probe` | `zeo-crc` / `zeo-xxhash` (use simple FNV/SipHash internal only for `core.map`) | Multiple competing hash algorithms; third-party native probes. |
| CLI argument/flag parsers | `typhon-zeo/src/cli/main.zeo` | `zeo-cli` | Strong API/ergonomic opinionation (subcommands, help layout, derive vs builder). `zeo-std` stops at raw `process.argument*`. |
| Structured logging / tracing facades | Common CLI/daemon pattern (`say` / `fail` wrappers) | `zeo-log` | Competing sink/filtering/level conventions (built cleanly on top of `core.fmt.Writer` once Stage 1 lands). |
| `dlopen` / `LoadLibrary` dynamic NIF loading | `typhon-zeo/src/port/custom_nif_abi*.c` | `zeo-dlopen` | Inherently `unsafe` ABI loading needed primarily by language runtimes and plugin hosts. |
| PTY master/slave, `TIOCSCTTY`, `TIOCSWINSZ` | `zeo-kernel/guest/src/desktopd/main.zeo` | `zeo-pty` | Niche terminal-emulator / multiplexor ioctl surface (`std.unix` should focus on portable POSIX fds/pipes/sockets/mmap). |
| Custom `epoll` / `kqueue` / `WSAPoll` event loop | `typhon-zeo/src/port/pollset*.c` | `zeo-poll` or VM-internal | Duplicates `std.reactor` (`libuv`) for callers wanting raw readiness polling over custom OS threads. |
| WebSocket handshake (`Sec-WebSocket-Accept`) | `typhon-zeo/src/crypto/mac.zeo` | `zeo-ws` | Application protocol depending on HTTP + SHA-1 + Base64. |
| SQLite / embedded databases, regex engines, Lua/Tree-sitter/JSON-C++ bindings | `zeo/examples/c-sqlite`, `c-lua`, `c-tree-sitter`, `cpp-nlohmann-json` | Dedicated ecosystem wrappers | Heavy C/C++ third-party dependencies. |
| BEAM loader/ETF/AOT, Cheney GC, SMP work-stealing/world-pause/epoch reclaim (`typhon_smp_alloc`), Wayland wire codecs | `typhon-zeo/src/beam/`, `smp/`, `zeo-kernel/guest/src/wayland_demo/` | Application-specific / runtime-internal | Domain-specific protocols and VM runtime internals (`zeo-std` keeps generic `std.cpu` / `std.sync` primitives only). |

---

## 7. Prioritized implementation waves

1. **Wave 1 — Everyday ergonomics and `core` completion (highest ROI, minimal native surface):**
   - `core.fmt` (`BufWriter`, `Writer`, `Formatter`, `Display`, radix `2..=36`) + `std.console.Writer` ([ADR-0021](adr/0021-explicit-formatting-writers-and-buffered-console-output.md))
   - `core.bytes` (`ends_with`, `find`, `find_byte`, `rfind_byte`, `compare`, `constant_time_equal`) and `core.ascii` (`is_hex_digit`, `is_alpha`, `is_alphanumeric`, `is_whitespace`, `to_upper`, `equal_ignore_ascii_case`, `hex_nibble`)
   - `core.decimal` typed integer and arbitrary-radix (`2..=36`) parsers (`parse_u8`..`u64`, `parse_i8`..`i64`, `parse_hex_u64`, `parse_u64_radix`/`parse_i64_radix`, cursor/prefix helpers)
   - `core.hex` and RFC 4648 `core.base64` caller-storage encoder/decoder modules
   - Freestanding zero-allocation `core.json.Writer` and pure-Zeo `core.utf16` codec
   - `SliceMut` overloads in `std.random.fill_slice`, `std.process.*_slice`, and `std.file.read_*_slice` / `next_entry_slice`
2. **Wave 2 — Hosted OS primitives:**
   - `std.console` `stdin` (`read_some` / `read_line`)
   - `std.process` subprocess `Command` / `Child` and `current_exe`
   - `std.file` open-handle `metadata` / `set_len` / `create_directory_all` / `map_read`, plus `std.unix` `set_nonblocking` / `chmod` / `memfd`
   - `std.thread` `current_id` / `available_parallelism`
   - `std.reactor.Waker` (`uv_async_t`) and `std.signal` shutdown integration
3. **Wave 3 — Cross-package vocabulary & collections:**
   - `core.ip` (`Ipv4Addr`, `Ipv6Addr`, `IpAddr`, `SocketAddr`) wired into `std.tcp` / `std.udp`
   - `core.vector` completion + slice `sort` / `binary_search` + explicit-allocator `Deque<T>`, `BinaryHeap<T>`, `Hash`/`Hasher`, and `core.map.HashMap<K, V>`
   - Pure-Zeo `zeo-http-types` (incremental HTTP/1.1 parser) + native `zeo-http-server` package built over `std.tcp` + `core.ip` (alongside incubated ecosystem packages like `zeo-cli`, `zeo-log`, `zeo-crypto`, `zeo-zlib`).
