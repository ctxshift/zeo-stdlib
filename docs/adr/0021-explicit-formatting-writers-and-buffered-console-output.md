---
status: proposed
---

# Explicit formatting writers and buffered console output

Introduce freestanding, pure-Zeo formatting writers (`core.fmt`), typed `StringBuilder` helpers, shortest-decimal float formatting adapters (`core.decimal`), and caller-buffered console writers (`std.console.Writer`) so Zeo applications and examples can format structured output without `printf`-style unsafety, hidden allocations, or repeated per-fragment helpers.

## Context

[ADR-0007](0007-start-console-output-with-text-and-explicit-formatting.md) intentionally limited initial console output to UTF-8 `Text`, and [ADR-0013](0013-format-numbers-into-caller-storage.md) put decimal integer and IEEE float formatting into caller-supplied `SliceMut` buffers. At the same time, [ADR-0004](0004-make-library-allocation-explicit.md) and [ADR-0016](0016-make-owned-data-explicit-in-core.md) established that Core facilities must work without an OS, heap, or hidden destructors, leaving growth and buffer policies owned by callers.

In practice, programs and instructional examples (such as `print_text` + `print_i32` in playground lessons) still have to repeat a 15-line helper around `[u8; 32]`, `std.fmt.format_i64`, `subslice`, `std.text.validate`, and `console.print` for every formatted value. That pattern has two problems:

1. **Boilerplate across every consumer:** formatting a line like `rectangle: area(6, 7) = 42` requires manual temporary arrays, manual UTF-8 revalidation of compiler-formatted ASCII digits, and custom helper boilerplate in every file.
2. **Syscall chatter:** splitting one output line across `print_text` and `print_i32` calls triggers a separate `fflush` / host write per fragment (7 native writes for a single line in the example above).

Meanwhile, [core.binary.Writer](../../packages/core/src/binary/binary.zeo) proved a clean, direct-Wasm freestanding pattern: a caller-owned `SliceMut<'a>` writer with overflow latching and saturating attempted-byte accounting.

The compiler's `intrinsic.fmt` namespace also currently occupies the compiler-level `fmt.*` lookup path under `use core;` and `use std;` for C-only primitives (`format_i64`, `write_text`, etc.), which are not lowered by the freestanding `direct-wasm` backend. Moving public formatting into pure-Zeo library modules resolves both portability and API composability.

## Decision

Adopt a layered, allocation-free formatting architecture ("Stage 1" pure library API now, designed directly as the lowering target for Stage 2 compile-time checked formatting):

### 1. Freestanding pure-Zeo `core.fmt` in `zeo-core`

Add `core.fmt` implemented entirely in Zeo (zero `extern C`, zero allocator dependency) so it compiles on both hosted targets and `wasm32-freestanding` / `wasm64-freestanding` via `--backend direct-wasm` ([verify-freestanding-core.py](../../scripts/verify-freestanding-core.py)).

- **Core error and sink contract:**
  - `FormatError { InsufficientCapacity, InvalidText, InvalidRadix, SinkError }`
  - `Writer` interface with `fn write_text(self: &mut Self, value: Text) -> Result<void, FormatError>;`
- **Stack-buffered `BufWriter<'a>`:**
  - Mirrors [core.binary.Writer](../../packages/core/src/binary/binary.zeo) over a caller-owned `SliceMut<'a>` with an overflow latch, `attempted` tracking, `written_slice`, `status`, and zero-copy `finish() -> Result<Text, FormatError>`.
  - Every write is atomic with respect to tokens and UTF-8 scalar boundaries: if remaining capacity is insufficient, no partial digits or text bytes are written and the overflow flag latches until `reset()`.
  - Provides typed decimal formatting (`i8`..`i128`, `isize`, `u8`..`u128`, `usize`), radix formatting (`write_hex_u64`, `write_upper_hex_u64`, `write_hex_padded_u64`, `write_bin_u64`, `write_oct_u64`, plus arbitrary-radix `2..=36` via `write_u64_radix` / `write_i64_radix`), `write_bool`, ASCII byte / Unicode scalar writing (`write_ascii`, `write_scalar`), `write_repeat`, `write_newline`, and pure-Zeo fixed-precision float formatting (`write_f64_fixed`, `write_f32_fixed`) with explicit `NaN`, `Inf`, `-Inf`, and `-0.0` handling.
- **Monomorphic `Formatter<'a>` and `Display` interface:**
  - `Display` uses a concrete `Formatter<'a>` (`fn fmt(self: &Self, f: &mut Formatter) -> Result<void, FormatError>;`) rather than a generic `<W: Writer>` method parameter, avoiding `M × N` specialization bloat and staying compatible with Zeo 0.3.2 (which does not yet allow generic interface methods).
  - Keep `Formatter<'a>`'s fields private (`Stage 1a` wraps a fixed `BufWriter<'a>`; once compiler support lands, `Stage 1b` can upgrade `Formatter<'a>` internally to Zig 0.15–style caller-buffered streaming drain into any `Writer` without changing any `impl Display` signature).
  - Define built-in `impl Display` in `zeo-core` for scalar primitives and `Text` (explicitly allowed by Zeo's package ownership rules), alongside generic free functions (`write_display<T: Display>`, `format_into<T: Display>`, and typed `write_*<W: Writer>` helpers).

### 2. Keep shortest-decimal Ryu float formatting decoupled in `core.decimal`

- Add `core.decimal.write_f64` and `write_f32` (formatting `NaN`, `Inf`, and `-Inf` cleanly before delegating finite numbers to [decimal.zeo](../../packages/core/src/decimal/decimal.zeo)'s `format_f64` / `format_f32`).
- Keeping shortest-decimal float conversion in `core.decimal` ensures importing `core.fmt` does not pull `core.decimal`'s C float shims into freestanding `direct-wasm` builds until pure-Zeo shortest-decimal conversion replaces the C shim.

### 3. Extend `core.string_builder.StringBuilder`

- Implement `core.fmt.Writer` for [StringBuilder](../../packages/core/src/string_builder/string_builder.zeo) (mapping `AllocError` / `TextError` explicitly to `FormatError`).
- Add inherent `append_*` convenience methods (`append_i32`, `append_i64`, `append_u64`, `append_usize`, `append_hex_u64`, `append_bool`, `append_f64_fixed`, `append_newline`) and free `append_display<T: core.fmt.Display>` while preserving caller-owned allocator policy.

### 4. Hosted `std.fmt` and caller-buffered `std.console.Writer<'a>`

- **`std.fmt` (`zeo-std`):** re-exports `core.fmt` primitives (matching `std.ascii` and `std.bytes`), exposes shortest-decimal `write_f64`/`write_f32` backed by `core.decimal`, and provides explicit-allocator `StringBuilder` helpers.
- **`std.console` (`zeo-std`):** preserves existing `print`, `println`, `eprint`, and `eprintln` in [console.zeo](../../packages/std/src/console/console.zeo), and adds `pub enum Stream { Stdout, Stderr }` plus caller-buffered `pub struct Writer<'a>` constructed via `console.stdout(buf)` or `console.stderr(buf)`:
  - Accumulates formatted UTF-8 text into the caller's `SliceMut<'a>` buffer and flushes automatically through `std.console_native.write` when the buffer fills (or chunks direct writes when a single string exceeds buffer capacity).
  - Never silently drops flush errors: exposes explicit `flush() -> Result<void, WriteError>`, retains the most recent `WriteError` for `take_error() -> Option<WriteError>`, and requires explicit `flush()` before the caller drops the writer.
  - Implements `core.fmt.Writer` so generic formatting routines, `BufWriter`, `StringBuilder`, and `console.Writer` compose uniformly.

The complete Stage 1 signatures and edge-case semantics live in [the Formatting API specification](../fmt-api.md).

## Compiler Prerequisites

Following [ADR-0003](0003-track-language-prerequisites-with-library-work.md), the matching compiler changes are specified in `zeo` ADR-0041 (`Compile-time checked formatting lowering and fmt namespace coexistence`):

1. **Phase A (required for Stage 1):** add a `FMT_OPERATIONS` allowlist in `zeo`'s `src/frontend/intrinsics.rs` (matching `TEXT_OPERATIONS` and `FFI_OPERATIONS`) so `use core; core.fmt.*` and `use std; std.fmt.*` resolve to the new stdlib modules while existing `intrinsic.fmt.*` callers continue to compile during migration.
2. **Phase B (optional Stage 1b ergonomics):** generic methods inside `impl` blocks (enabling `w.write_display::<T>(&value)` syntax) and checked `ViewMut` / struct-borrowed-view support for `Result`-returning `Text` drain callbacks so `Formatter<'a>` can stream through caller-owned scratch buffers into `StringBuilder`, `console.Writer`, and `file.Writer`.
3. **Phase C (Stage 2):** compile-time checked format-string lowering targeting `core.fmt.Writer` / `Display` / `Formatter` directly, replacing `intrinsic.fmt.*` and explicit chains of `write_text` / `write_i32` calls.

## Alternatives Considered

- **C-style variadic `printf`:** Rejected. Untyped varargs violate soundness (`Core Value #1`), cannot check user types, and encourage C buffer conventions.
- **Zig-style `comptime` format string with `anytype` tuple:** Rejected for Zeo. It depends on unconstrained duck-typed generics and arbitrary compile-time string/type introspection, conflicting with Zeo's bounded `comptime` and definition-site generic checking.
- **Pure-library runtime template function (`fmt.buf_print(&mut buf, "area({}, {}) = {}", &[Arg.I32(w), ...])`):** Considered and not adopted as the primary API. While expressible in Zeo 0.3.2, it shifts format-string/arity mistakes from compile time to runtime, forces boxing arguments into an explicit array/enum at every call site, and resists user-defined `Display` types. Wait-free typed `Writer` calls cover Stage 1 cleanly and become the exact lowering target for Stage 2 compile-time checked formatting.
- **Generic `Display.fmt<W: Writer>`:** Rejected. Zeo 0.3.2 does not support generic interface methods, and parameterizing every `Display` impl on writer type multiplies monomorphized code across types and writers. A concrete `Formatter<'a>` mirrors Rust's `core::fmt::Formatter` and Zig 0.15's `std.Io.Writer` rationale.
- **Adding `print_i32`, `eprint_i32`, `println_i64`, etc. directly to `std.console`:** Rejected as the primary solution. Adding N×M per-type functions explodes API surface and still forces one native write per value instead of buffered line assembly.

## Consequences

- **Positive:** Playground examples and user applications drop custom `print_i32` / `print_text` helpers, avoid per-fragment `write`/`fflush` syscalls, gain freestanding `direct-wasm` numeric formatting, and reuse one composition model (`core.fmt.Writer`) across stack buffers, `StringBuilder`, and `std.console`.
- **Negative / trade-offs:** Before Stage 2 lands in the compiler, multi-argument formatting still uses explicit `try w.write_text(...)` / `try w.write_i32(...)` calls rather than format strings, and callers of `std.console.Writer` must remember an explicit `try out.flush()` because Zeo has no implicit destructors ([ADR-0019](0019-expose-streaming-io-and-consuming-close.md)).
- **Migration path:** Once Phase A (`FMT_OPERATIONS`) and Stage 1 land, existing playground examples and stdlib tests can move off `intrinsic.fmt.format_i64` + `std.text.validate` + `console.print` to `std.console.stdout(&mut buf)` without changing existing `std.console.print`/`println` signatures.

## Open Questions

The following choices should be ratified before implementing Stage 1:

1. **Method naming on `BufWriter` / `std.console.Writer` / `StringBuilder`:** keep explicit `write_*` / `append_*` names (`write_text`, `write_i32`, `write_hex_u64`) consistent with `core.binary.Writer` and `StringBuilder.append`, or prefer shorter names (`text`, `i32`, `hex_u64`)? (Draft API in [fmt-api.md](../fmt-api.md) uses `write_*` for writers and `append_*` for `StringBuilder`.)
2. **Error vocabulary unification vs separation:** have `std.console.Writer` return `WriteError` natively while its `impl core.fmt.Writer` maps `WriteError` to `FormatError.SinkError` (preserving detailed OS error codes via `take_error()`), or standardize on a richer error type?
3. **Line-buffering policy for `console.Writer`:** flush strictly when the caller's buffer fills or `flush()` is called (deterministic zero-surprise buffering), or auto-flush on `\n` in `write_newline()` / `write_text()`?
