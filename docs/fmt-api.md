# Formatting writers and buffered console API (Stage 1)

The [Core API reference](core-api.md#formatting-into-caller-storage) covers the
implemented `BufWriter` and `Writer` surface for text, scalars, booleans, and
integers through 64 bits. The remaining signatures below describe planned work.

This document specifies the Stage 1 pure-Zeo formatting API across `zeo-core` and `zeo-std`, proposed by [ADR-0021](adr/0021-explicit-formatting-writers-and-buffered-console-output.md) and building on [ADR-0007](adr/0007-start-console-output-with-text-and-explicit-formatting.md) and [ADR-0013](adr/0013-format-numbers-into-caller-storage.md).

Import `use core.fmt;` to use the Core writer on Zeo 0.3.2. Phase A of
`zeo` ADR-0041 covers root-qualified lookup under `use core;` and `use std;`
alongside the legacy formatting intrinsics.

---

## 1. Layering and target support

Formatting is decoupled from both output sinks and heap allocation:

| Module | Package | Storage / sink | Freestanding `direct-wasm` | Hosted / WASI |
| --- | --- | --- | --- | --- |
| `core.fmt` | `zeo-core` | Caller-owned `SliceMut` (`BufWriter`), `Writer`, `Formatter`, `Display`, pure-Zeo decimal/radix/fixed floats | Yes (zero C, zero alloc) | Yes |
| `core.decimal` | `zeo-core` | Caller-owned `SliceMut` / `W: core.fmt.Writer` shortest-decimal floats (Ryu C source) | Excluded until pure-Zeo | Yes |
| `core.string_builder` | `zeo-core` | Caller-selected `FixedAllocator` or `HeapAllocator` (`StringBuilder`) | Alloc-gated | Yes |
| `std.fmt` | `zeo-std` | Re-exports `core.fmt` + shortest-decimal `write_f64`/`write_f32` + explicit-alloc helpers | N/A | Yes |
| `std.console` | `zeo-std` | Caller-owned `SliceMut` line/stream buffer (`console.Writer<'a>`) flushing to `stdout`/`stderr` | N/A | Yes |

Design invariants:
- **Zero hidden heap allocation:** callers pass stack arrays (`SliceMut`), `StringBuilder`, or an explicit allocator.
- **Explicit errors:** capacity overflow, UTF-8 validation errors, and native write failures return typed `Result` values (`FormatError` or `WriteError`); no hidden panics.
- **Valid UTF-8 by construction:** sinks implementing `Writer` accept only `Text`, and primitives format pure ASCII bytes (`'0'..'9'`, `'-'`, `'a'..'f'`, etc.). Wrapping `SliceMut` once in `BufWriter` also avoids `SliceMut` move-exhaustion across consecutive writes ([library-code-quality.md](library-code-quality.md)).

---

## 2. `core.fmt` (`packages/core/src/fmt/fmt.zeo`)

### 2.1 Errors and `Writer` interface

```zeo
pub derive(Eq) enum FormatError {
    InsufficientCapacity,
    InvalidText,
    InvalidRadix,
    SinkError,
}

pub interface Writer {
    fn write_text(self: &mut Self, value: Text) -> Result<void, FormatError>;
}
```

- `InsufficientCapacity`: caller-owned fixed buffer (`BufWriter` or `StringBuilder` over exhausted `FixedAllocator`) cannot hold the full formatted token.
- `InvalidText`: UTF-8 validation failed (for example `core.text.validate` on `BufWriter.finish()` or `StringBuilder.view()`).
- `InvalidRadix`: caller passed a radix outside `2..=36` to `write_u64_radix` or `write_i64_radix`.
- `SinkError`: underlying I/O or allocator sink failed (`console.Writer` write failure or heap `AllocError` when `Writer` is invoked generically).

### 2.2 `BufWriter<'a>` (caller-owned `SliceMut<'a>`)

Mirrors [core.binary.Writer](../packages/core/src/binary/binary.zeo) for UTF-8 text:

```zeo
pub struct BufWriter<'a> {
    bytes: SliceMut<'a>,
    offset: usize,
    attempted: usize,
    overflowed: bool,
}
```

#### Lifecycle and state inspection

| Method | Signature | Semantics |
| --- | --- | --- |
| `new` | `pub fn new(bytes: SliceMut<'a>) -> BufWriter<'a>` | Constructs an empty writer over caller storage. |
| `written` | `pub fn written(self: &Self) -> usize` | Valid committed UTF-8 byte count so far. |
| `attempted` | `pub fn attempted(self: &Self) -> usize` | Total bytes requested (saturates at max `usize`), useful for sizing retry buffers. |
| `capacity` | `pub fn capacity(self: &Self) -> usize` | Total capacity of `bytes`. |
| `remaining` | `pub fn remaining(self: &Self) -> usize` | `capacity - written`. |
| `overflowed` | `pub fn overflowed(self: &Self) -> bool` | `true` once any write exceeded `remaining`. |
| `reset` | `pub fn reset(self: &mut Self) -> void` | Resets `offset = 0`, `attempted = 0`, `overflowed = false` for buffer reuse. |
| `written_slice` | `pub fn written_slice(self: &Self) -> Slice` | Immutable byte view of `0..written`. |
| `status` | `pub fn status(self: &Self) -> Result<usize, FormatError>` | Returns `Ok(written)` or `Err(FormatError.InsufficientCapacity)` if latched. |
| `finish` | `pub fn finish(self: &Self) -> Result<Text, FormatError>` | Returns `Err(InsufficientCapacity)` if latched; otherwise validates `written_slice()` and returns `Text` tied to `self`. |

#### Overflow latch and token atomicity

1. Every write checks capacity **before** mutating `bytes`. If the formatted output exceeds `remaining()`:
   - No bytes are written (preventing truncated numbers or split multibyte UTF-8 scalars).
   - `overflowed` latches to `true`.
   - `attempted` still saturating-adds the failed write's byte length.
   - `InsufficientCapacity` is returned immediately.
2. While `overflowed()` is `true`, valid writes update `attempted` and return `Err(FormatError.InsufficientCapacity)` until `reset()`. Invalid arguments return their own error with no byte count change.

#### Inherent formatting methods on `impl<'a> BufWriter<'a>`

- **Text & scalars:**
  - `write_text(self: &mut Self, value: Text) -> Result<void, FormatError>`
  - `write_ascii(self: &mut Self, byte: u8) -> Result<void, FormatError>` (rejects `byte >= 128` or formats single ASCII byte? Decision: reject non-ASCII or accept valid UTF-8 `u32` scalar via `write_scalar`; `write_ascii` rejects `byte >= 128` with `FormatError.InvalidText` so `BufWriter` never becomes non-UTF-8!)
  - `write_scalar(self: &mut Self, scalar: u32) -> Result<void, FormatError>` (UTF-8 encodes valid Unicode scalar values `0..=0x10FFFF` excluding surrogates `0xD800..=0xDFFF`; invalid scalars return `FormatError.InvalidText`)
  - `write_newline(self: &mut Self) -> Result<void, FormatError>` (writes `"\n"`)
  - `write_repeat(self: &mut Self, part: Text, count: usize) -> Result<void, FormatError>` (checked total byte calculation `len(part) * count` before writing)
- **Booleans & integers (decimal):**
  - `write_bool(self: &mut Self, value: bool) -> Result<void, FormatError>` (`"true"` / `"false"`)
  - `write_i8`, `write_i16`, `write_i32`, `write_i64`, `write_i128`, `write_isize` (`(self: &mut Self, value: T) -> Result<void, FormatError>`)
  - `write_u8`, `write_u16`, `write_u32`, `write_u64`, `write_u128`, `write_usize` (`(self: &mut Self, value: T) -> Result<void, FormatError>`)
  - Implemented cleanly in pure Zeo via unsigned division helpers on `u64`/`u128` (already proven in `core.decimal.format_u128`/`format_i128`).
- **Radix integers (no `0x` / `0b` / `0o` prefix unless requested cleanly by caller):**
  - `write_hex_u64(self: &mut Self, value: u64) -> Result<void, FormatError>` (`0`..`ffffffffffffffff`, lowercase)
  - `write_upper_hex_u64(self: &mut Self, value: u64) -> Result<void, FormatError>` (`0`..`FFFFFFFFFFFFFFFF`, uppercase)
  - `write_hex_padded_u64(self: &mut Self, value: u64, width: usize) -> Result<void, FormatError>` (zero-pads with `'0'` up to `width`; never truncates if value needs more digits)
  - `write_bin_u64(self: &mut Self, value: u64) -> Result<void, FormatError>`
  - `write_oct_u64(self: &mut Self, value: u64) -> Result<void, FormatError>`
  - `write_u64_radix(self: &mut Self, value: u64, radix: u8) -> Result<void, FormatError>` (valid radices `2..=36`, lowercase digits `0-9a-z`; returns `FormatError.InvalidRadix` outside `2..=36` before mutating `bytes`)
  - `write_i64_radix(self: &mut Self, value: i64, radix: u8) -> Result<void, FormatError>` (valid radices `2..=36`, lowercase digits `0-9a-z` with leading `'-'` for negative values; returns `FormatError.InvalidRadix` outside `2..=36`)
- **Pure-Zeo fixed-precision IEEE floats (freestanding-safe):**
  - `write_f64_fixed(self: &mut Self, value: f64, decimals: u8) -> Result<void, FormatError>`
  - `write_f32_fixed(self: &mut Self, value: f32, decimals: u8) -> Result<void, FormatError>`
  - Formats `"NaN"`, `"Inf"`, `"-Inf"`, preserves `"-0"` / `"-0.0..."`, and mirrors the existing pure-C logic in `src/codegen/runtime/fmt.c` (`zeo_fmt_f64`) rewritten in pure Zeo using IEEE bit inspection (`std.num.to_bits` / `core.num.to_bits`).
  - For shortest-decimal round-tripping output on hosted/WASI targets, use `core.decimal.write_f64` / `std.fmt.write_f64`.

`impl Writer for BufWriter` uses the same checked append operation as the inherent `write_text` method.

### 2.3 `Formatter<'a>` and `Display` interface

To avoid `M × N` generic specialization and respect Zeo 0.3.2's prohibition on generic interface methods, `Display` formats into a single concrete `Formatter<'a>`:

```zeo
pub struct Formatter<'a> {
    buf: BufWriter<'a>,
}

pub interface Display {
    fn fmt(self: &Self, f: &mut Formatter) -> Result<void, FormatError>;
}
```

- `Formatter<'a>` keeps its internal representation **private** and exposes the same `write_*` methods as `BufWriter<'a>`, plus `finish(self: &Self) -> Result<Text, FormatError>` / `written` / `overflowed`.
- **Stage 1a → Stage 1b upgrade path:** Stage 1a constructs `Formatter<'a>` over a caller-provided scratch `BufWriter<'a>` (zero hidden interfaces). Once compiler Phase B adds `ViewMut` support for `Text` + `Result` drain callbacks inside structs, `Formatter<'a>` can gain an optional drain callback into any `Writer` (Zig 0.15 `Writer` model) with **zero breaking changes** to any `impl Display`.
- **Built-in `Display` implementations in `zeo-core`:**
  - `bool`, `i8`, `i16`, `i32`, `i64`, `i128`, `isize`, `u8`, `u16`, `u32`, `u64`, `u128`, `usize`, and `Text`.
  - Allowed by Zeo's package ownership rule because `zeo-core` owns `Display`.

#### Formatting generic values and generic writers

Zeo 0.3.2 does not allow generic methods inside `impl` blocks, so polymorphic combinators are provided as module-level functions in `core.fmt`:

```zeo
// Format any Display value into an existing Formatter
pub fn write<T: Display>(f: &mut Formatter, value: &T) -> Result<void, FormatError> {
    return T.fmt(value, f);
}

// Format a Display value into caller SliceMut storage and borrow the result as Text
pub fn format_into<'a, T: Display>(output: SliceMut<'a>, value: &T) -> Result<Text<'a>, FormatError>

// Format a Display value into any Writer using a caller-supplied 128-byte scratch buffer
pub fn write_display_buffered<W: Writer, T: Display>(
    writer: &mut W,
    scratch: SliceMut,
    value: &T,
) -> Result<void, FormatError>

// Direct Writer generic helpers (format into stack scratch and forward via W.write_text)
pub fn write_text<W: Writer>(writer: &mut W, value: Text) -> Result<void, FormatError>
pub fn write_newline<W: Writer>(writer: &mut W) -> Result<void, FormatError>
pub fn write_bool<W: Writer>(writer: &mut W, value: bool) -> Result<void, FormatError>
pub fn write_i32<W: Writer>(writer: &mut W, value: i32) -> Result<void, FormatError>
pub fn write_i64<W: Writer>(writer: &mut W, value: i64) -> Result<void, FormatError>
pub fn write_u64<W: Writer>(writer: &mut W, value: u64) -> Result<void, FormatError>
pub fn write_usize<W: Writer>(writer: &mut W, value: usize) -> Result<void, FormatError>
pub fn write_hex_u64<W: Writer>(writer: &mut W, value: u64) -> Result<void, FormatError>
pub fn write_u64_radix<W: Writer>(writer: &mut W, value: u64, radix: u8) -> Result<void, FormatError>
pub fn write_i64_radix<W: Writer>(writer: &mut W, value: i64, radix: u8) -> Result<void, FormatError>
pub fn write_f64_fixed<W: Writer>(writer: &mut W, value: f64, decimals: u8) -> Result<void, FormatError>
```

---

## 3. `core.decimal` & `core.string_builder` additions

### 3.1 `core.decimal` (`packages/core/src/decimal/decimal.zeo`)

Add shortest-decimal writer adapters without making `core.fmt` depend on C float sources:

```zeo
pub fn write_f64<W: core.fmt.Writer>(writer: &mut W, value: f64) -> Result<void, core.fmt.FormatError>
pub fn write_f32<W: core.fmt.Writer>(writer: &mut W, value: f32) -> Result<void, core.fmt.FormatError>
```

Behavior:
- Inspects non-finite IEEE inputs first (writing `"NaN"`, `"-Inf"`, or `"Inf"` cleanly instead of failing with `FormatError.NonFinite`, while keeping existing `decimal.format_f64` / `format_f32` behavior unchanged for callers expecting `FormatError.NonFinite`).
- For finite inputs, formats into a fixed stack `[u8; 32]` buffer via `format_f64` / `format_f32`, validates ASCII digits as `Text`, and delegates to `W.write_text`.

### 3.2 `core.string_builder` (`packages/core/src/string_builder/string_builder.zeo`)

Preserve explicit allocator ownership (`fixed` / `heap` / `release`) and add:

```zeo
impl core.fmt.Writer for StringBuilder {
    fn write_text(self: &mut Self, value: Text) -> Result<void, core.fmt.FormatError>
}
```

And inherent convenience methods on `impl StringBuilder`:
- `append_newline(self: &mut Self) -> Result<void, AllocError>`
- `append_bool(self: &mut Self, value: bool) -> Result<void, AllocError>`
- `append_i32(self: &mut Self, value: i32) -> Result<void, AllocError>`
- `append_i64(self: &mut Self, value: i64) -> Result<void, AllocError>`
- `append_u64(self: &mut Self, value: u64) -> Result<void, AllocError>`
- `append_usize(self: &mut Self, value: usize) -> Result<void, AllocError>`
- `append_hex_u64(self: &mut Self, value: u64) -> Result<void, AllocError>`
- `append_f64_fixed(self: &mut Self, value: f64, decimals: u8) -> Result<void, AllocError>`

Plus free function `append_display<T: core.fmt.Display>(builder: &mut StringBuilder, value: &T, scratch: SliceMut) -> Result<void, core.fmt.FormatError>`.

---

## 4. `std.fmt` & `std.console.Writer<'a>` (`zeo-std`)

### 4.1 `std.fmt` (`packages/std/src/fmt/fmt.zeo`)

Follows the same forwarding pattern as [std.ascii](../packages/std/src/ascii/ascii.zeo):
- Re-exports `FormatError`, `Writer`, `BufWriter`, `Formatter`, `Display`, and `core.fmt`'s `write_*` / `format_into` helpers.
- Re-exports hosted shortest-decimal `write_f64` / `write_f32` from `core.decimal`.
- Provides `format_owned<'a, T: core.fmt.Display>(allocator: &'a core.mem.HeapAllocator, capacity: usize, scratch: SliceMut, value: &T) -> Result<OwnedString<'a>, FormatError>` for callers opting into an explicit `HeapAllocator`.

### 4.2 `std.console` (`packages/std/src/console/console.zeo`)

Existing top-level helpers stay unchanged:
- `pub struct WriteError { pub native_code: i32, pub written: usize }`
- `pub fn print(value: Text) -> Result<void, WriteError>`
- `pub fn eprint(value: Text) -> Result<void, WriteError>`
- `pub fn println(value: Text) -> Result<void, WriteError>`
- `pub fn eprintln(value: Text) -> Result<void, WriteError>`

Add caller-buffered output streams:

```zeo
pub enum Stream {
    Stdout,
    Stderr,
}

pub struct Writer<'a> {
    bytes: SliceMut<'a>,
    offset: usize,
    stream: Stream,
    last_error: Option<WriteError>,
}

pub fn stdout<'a>(bytes: SliceMut<'a>) -> Writer<'a>
pub fn stderr<'a>(bytes: SliceMut<'a>) -> Writer<'a>
```

#### Semantics of `std.console.Writer<'a>`

| Method | Signature | Behavior |
| --- | --- | --- |
| `new` | `pub fn new(bytes: SliceMut<'a>, stream: Stream) -> Writer<'a>` | Same as `console.stdout(buf)` / `console.stderr(buf)`. |
| `buffered` | `pub fn buffered(self: &Self) -> usize` | Current buffered byte count in `bytes`. |
| `capacity` | `pub fn capacity(self: &Self) -> usize` | Capacity of caller buffer (`core.mem.len(bytes)`). |
| `take_error` | `pub fn take_error(self: &mut Self) -> Option<WriteError>` | Retrieves and clears the last native `WriteError` (primarily when called through `core.fmt.Writer` which returns `FormatError.SinkError`). |
| `flush` | `pub fn flush(self: &mut Self) -> Result<void, WriteError>` | Writes `0..offset` in 1024-byte chunks via `std.console_native.write`, shifting any unwritten tail on partial failure or resetting `offset = 0` on success. |
| `write_text` | `pub fn write_text(self: &mut Self, value: Text) -> Result<void, WriteError>` | Appends `value` to `bytes`; if it does not fit, calls `try self.flush()`. If `len(value) > capacity()`, writes `value` directly via chunked `console_native.write`; if `capacity() == 0`, acts as an unbuffered pass-through. |
| `write_line` | `pub fn write_line(self: &mut Self, value: Text) -> Result<void, WriteError>` | `try self.write_text(value); return self.write_newline();` (auto-flush on `\n` open question — see ADR-0021). |
| `write_newline` | `pub fn write_newline(self: &mut Self) -> Result<void, WriteError>` | Buffers `"\n"` (flushing buffer first if full). |
| `write_bool`, `write_i32`, `write_i64`, `write_u64`, `write_usize`, `write_hex_u64`, `write_f64`, `write_f64_fixed` | `-> Result<void, WriteError>` | Formats ASCII digits into a small stack scratch array (or directly into `bytes`) without UTF-8 revalidation and buffers via `write_text` / slice copy. |

And implement `core.fmt.Writer`:

```zeo
impl<'a> core.fmt.Writer for Writer<'a> {
    fn write_text(self: &mut Self, value: Text) -> Result<void, core.fmt.FormatError> {
        match self.write_text(value) {
            Result.Ok => { return Result.Ok; }
            Result.Err(err) => {
                (*self).last_error = Option.Some(err);
                return Result.Err(core.fmt.FormatError.SinkError);
            }
        }
    }
}
```

**Important resource note:** `console.Writer<'a>` is a plain borrowed struct (not a `resource struct`), mirroring [core.binary.Writer](../packages/core/src/binary/binary.zeo), so callers must invoke `try out.flush()` explicitly before discarding it if they want buffered bytes emitted. Dropping `out` without `flush()` leaves unwritten bytes in the caller's stack array (no OS handle or heap allocation is leaked).

---

## 5. Before / after progression (`lesson_01_rectangle`)

### Today (Zeo 0.3.2): 57 lines, repeated `print_text` + `print_i32`, 7 native writes

```zeo
fn main() -> i32 {
    const width: i32 = 6;
    const height: i32 = 7;
    const result = area(width, height);

    print_text("rectangle: area(");
    print_i32(width);
    print_text(", ");
    print_i32(height);
    print_text(") = ");
    print_i32(result);
    print_text("\n");
    ...
}

fn print_i32(value: i32) -> void {
    var storage: [u8; 32] = [0; 32];
    match std.fmt.format_i64(std.num.assert_exact(i64, value), std.mem.slice_mut_from_array(&mut storage)) {
        Option.Some(n) => {
            match std.text.validate(std.mem.subslice(std.mem.slice_from_array(&storage), 0, n)) {
                Result.Ok(text) => { _ = console.print(text); }
                Result.Err(_) => {}
            }
        }
        Option.None => {}
    }
}
```

### With Stage 1 (`std.console.Writer`): zero custom helpers, 1 native write, explicit error handling

```zeo
use std;
use std.console;

fn area(width: i32, height: i32) -> i32 {
    return width * height;
}

fn run() -> Result<i32, console.WriteError> {
    const width: i32 = 6;
    const height: i32 = 7;
    const result = area(width, height);

    var buf: [u8; 128] = [0; 128];
    var out = console.stdout(std.mem.slice_mut_from_array(&mut buf));
    try out.write_text("rectangle: area(");
    try out.write_i32(width);
    try out.write_text(", ");
    try out.write_i32(height);
    try out.write_text(") = ");
    try out.write_i32(result);
    try out.write_newline();
    try out.flush();

    if result == width * height {
        return Result.Ok(0);
    }
    return Result.Ok(1);
}

fn main() -> i32 {
    match run() {
        Result.Ok(code) => { return code; }
        Result.Err(_) => { return 1; }
    }
}
```

### Preview with Stage 2 (compiler-checked formatting lowering, `zeo` ADR-0041)

```zeo
try fmt!(&mut out, "rectangle: area({}, {}) = {}\n", width, height, result);
try out.flush();
```

---

## 6. Planned verification matrix

1. **`zeo-core` unit tests (`packages/core/src/fmt/fmt_test.zeo`):**
   - Boundary integers (`i8`/`i16`/`i32`/`i64`/`i128` min/max, `0`, negative values, `u128` max).
   - Radix padding and case (`hex`, `upper_hex`, `hex_padded`, `bin`, `oct`).
   - Overflow latch, atomicity on exact-capacity and capacity-minus-one boundaries, `attempted()` accuracy, `reset()` reuse, UTF-8 scalar boundary safety.
   - `write_f64_fixed` / `write_f32_fixed` edge cases (`-0.0`, `NaN`, `Inf`, `-Inf`, carry rounding `9.999` -> `10.00`).
   - `Display` formatting through `Formatter` and `format_into`.
2. **Freestanding `direct-wasm` proof ([verify-freestanding-core.py](../scripts/verify-freestanding-core.py)):**
   - Add `core.fmt` assertions to `tests/freestanding-core-consumer` verifying `wasm32-freestanding` and `wasm64-freestanding` produce zero host imports and zero C compilation steps.
3. **Hosted & WASI `zeo-std` tests:**
   - `std.console.Writer` buffer auto-flush across multiple small writes, single write exceeding buffer capacity, zero-capacity pass-through, `WriteError` propagation via both `console.Writer` and `core.fmt.Writer` (`take_error`), plus `std.fmt` Ryu float formatting.
