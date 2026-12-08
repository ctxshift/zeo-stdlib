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
- **`Display` interface:**
  - `Display.fmt` takes a concrete `&mut BufWriter`. Each value type can format into any sink by writing into caller scratch storage and passing the resulting text through `Writer.write_text`.
  - Define `impl Display` for booleans, integers, and `Text`, alongside the generic free functions `write<T>`, `format_into<T>`, and `write_display_buffered<W, T>`.
  - Reserve a separate streaming formatter for use cases that need it once borrowed sink views are available.

### 2. Keep shortest-decimal Ryu float formatting decoupled in `core.decimal`

- Add `core.decimal.write_f64` and `write_f32` (formatting `NaN`, `Inf`, and `-Inf` cleanly before delegating finite numbers to [decimal.zeo](../../packages/core/src/decimal/decimal.zeo)'s `format_f64` / `format_f32`).
- Keeping shortest-decimal float conversion in `core.decimal` ensures importing `core.fmt` does not pull `core.decimal`'s C float shims into freestanding `direct-wasm` builds until pure-Zeo shortest-decimal conversion replaces the C shim.

### 3. Extend `core.string_builder.StringBuilder`

- Implement `core.fmt.Writer` for [StringBuilder](../../packages/core/src/string_builder/string_builder.zeo) and map allocator failures to `FormatError.SinkError`.
- Add typed `append_*` functions and `append_display<T: core.fmt.Display>` with explicit caller-owned allocation and scratch storage.

### 4. Hosted `std.fmt` and caller-buffered `std.console.Writer<'a>`

- **`std.fmt` (`zeo-std`):** forwards the `core.fmt` formatting functions and exposes shortest-decimal `write_f64` and `write_f32` backed by `core.decimal`.
- **`std.console` (`zeo-std`):** preserves existing `print`, `println`, `eprint`, and `eprintln` in [console.zeo](../../packages/std/src/console/console.zeo), and adds `pub enum Stream { Stdout, Stderr }` plus caller-buffered `pub struct Writer<'a>` constructed via `console.stdout(buf)` or `console.stderr(buf)`:
  - Accumulates formatted UTF-8 text into the caller's `SliceMut<'a>` buffer and flushes automatically through `std.console_native.write` when the buffer fills (or chunks direct writes when a single string exceeds buffer capacity).
  - Writing and flushing return `Result<void, FormatError>`. On a native failure the writer returns `SinkError` and provides details through `take_error()`. Callers flush explicitly before dropping the writer.
  - Implements `core.fmt.Writer` so generic formatting routines, `BufWriter`, `StringBuilder`, and `console.Writer` compose uniformly.

The complete Stage 1 signatures and edge-case semantics live in [the Formatting API specification](../fmt-api.md).

## Compiler Prerequisites

Following [ADR-0003](0003-track-language-prerequisites-with-library-work.md), the matching compiler changes are specified in `zeo` ADR-0041 (`Compile-time checked formatting lowering and fmt namespace coexistence`):

1. **Phase A:** Move maintained consumers to library formatting and retire the compiler intrinsic fallback.
2. **Phase B:** Generic methods and checked borrowed sink views can support a streaming formatter when needed.
3. **Phase C:** Lower compile-time checked format strings to the library formatting contracts.

## Alternatives Considered

- **C-style variadic `printf`:** Rejected. Untyped varargs violate soundness (`Core Value #1`), cannot check user types, and encourage C buffer conventions.
- **Zig-style `comptime` format string with `anytype` tuple:** Rejected for Zeo. It depends on unconstrained duck-typed generics and arbitrary compile-time string/type introspection, conflicting with Zeo's bounded `comptime` and definition-site generic checking.
- **Pure-library runtime template function (`fmt.buf_print(&mut buf, "area({}, {}) = {}", &[Arg.I32(w), ...])`):** Considered and not adopted as the primary API. While expressible in Zeo 0.3.2, it shifts format-string/arity mistakes from compile time to runtime, forces boxing arguments into an explicit array/enum at every call site, and resists user-defined `Display` types. Wait-free typed `Writer` calls cover Stage 1 cleanly and become the exact lowering target for Stage 2 compile-time checked formatting.
- **Generic `Display.fmt<W: Writer>`:** Each implementation would specialize across writer types and require generic interface methods. A concrete `BufWriter` keeps one implementation per formatted type.
- **Adding `print_i32`, `eprint_i32`, `println_i64`, etc. directly to `std.console`:** Rejected as the primary solution. Adding N×M per-type functions explodes API surface and still forces one native write per value instead of buffered line assembly.

## Consequences

- **Positive:** Playground examples and user applications drop custom `print_i32` / `print_text` helpers, avoid per-fragment `write`/`fflush` syscalls, gain freestanding `direct-wasm` numeric formatting, and reuse one composition model (`core.fmt.Writer`) across stack buffers, `StringBuilder`, and `std.console`.
- **Negative / trade-offs:** Before Stage 2 lands in the compiler, multi-argument formatting still uses explicit `try w.write_text(...)` / `try w.write_i32(...)` calls rather than format strings, and callers of `std.console.Writer` must remember an explicit `try out.flush()` because Zeo has no implicit destructors ([ADR-0019](0019-expose-streaming-io-and-consuming-close.md)).
- **Migration path:** Once Phase A (`FMT_OPERATIONS`) and Stage 1 land, existing playground examples and stdlib tests can move off `intrinsic.fmt.format_i64` + `std.text.validate` + `console.print` to `std.console.stdout(&mut buf)` without changing existing `std.console.print`/`println` signatures.

Newlines use the same buffer capacity rules as other text.
