# Initial portable core API

`zeo-core` contains the implementations. `zeo-std` exposes the same functions
under its `ascii` and `bytes` modules so a hosted consumer can depend on one
package. Most implementations are Zeo source. Decimal float conversion includes
pinned portable C source compiled with the package; it requires no OS, heap,
scheduler, or prebuilt native library.

## Freestanding direct Wasm

Zeo 0.3.2 builds `core.ascii`, `core.base64`, `core.binary`, `core.bits`,
`core.bytes`, `core.fmt`, `core.hex`, `core.json_writer`, `core.ring`,
`core.text`, `core.path`, `core.url`, `core.time`, `core.testing`, and `core.utf16`
for `wasm32-freestanding` and `wasm64-freestanding` using
`--backend direct-wasm`. These operations use Zeo
source, caller storage where needed, and zero heap allocation. A consumer with
these imports can emit a relocatable Wasm object with `--emit-object` or build a
Wasm module with zero host imports.

Zeo 0.3.4 also supports the `core.decimal` integer and radix parsers through 64
bits on both freestanding targets. Calling a floating-point conversion still
requires Core's C sources. The fixed-storage constructors used by `core.buffer`,
`core.string_builder`, and `core.json` rely on fallible fixed allocation, which
the Zeo 0.3.2 direct-Wasm backend cannot lower.

Run the verification script from the repository root with a Node.js runtime
that supports WebAssembly memory64 and a configured host C toolchain.

```sh
python scripts/verify-freestanding-core.py --zeo PATH_TO_ZEO
```

The script checks both relocatable objects for their Wasm linking metadata and
absence of native build steps and runs the same checks in both import-free Wasm
modules and a hosted test executable. It also checks that `--emit-object`
rejects a float parser call because it needs C compilation. The fixture depends only
on `zeo-core`. [Consumer manifest](../tests/freestanding-core-consumer/package.toml)

## ASCII and bytes

| Function | Contract |
| --- | --- |
| `ascii.is_digit`, `is_alpha`, `is_alphanumeric`, `is_hex_digit` | Test ASCII decimal digits, letters, their union, or hexadecimal digits. |
| `ascii.is_whitespace`, `is_control` | Whitespace covers space and bytes 0x09 through 0x0D. Control covers bytes 0x00 through 0x1F and 0x7F. |
| `ascii.to_lower`, `to_upper` | Fold ASCII letters to the requested case and preserve other bytes. |
| `ascii.equal_ignore_ascii_case(left, right)` | Compares slices after folding ASCII letters. Other bytes compare exactly. |
| `ascii.hex_nibble(byte)` | Returns the value of an ASCII hexadecimal digit or `None`. |
| `bytes.equal(left, right)` | Compares lengths and byte contents, including zero bytes. |
| `bytes.constant_time_equal(left, right)` | Checks lengths first. For equal lengths the source scans every byte, accumulating differences without content-dependent branches. Timing across compiled targets depends on optimization and hardware. |
| `bytes.starts_with`, `ends_with` | Tests for a matching prefix or suffix. An empty prefix or suffix always matches. |
| `bytes.compare(left, right)` | Returns −1, 0, or 1 in lexicographic order over unsigned bytes. A proper prefix sorts first. |
| `bytes.find(value, needle)` | Returns the first matching byte offset or `None`. An empty needle matches at offset zero. |
| `bytes.find_byte`, `rfind_byte` | Return the first or last matching byte offset or `None`. |
| `bytes.index_of_any(value, needles)` | Returns the first offset in `value` matching any byte in `needles` or `None`. |
| `bytes.trim_start(value)` | Borrows the suffix following the initial run of ASCII whitespace. |

These functions use borrowed `Slice` views without allocation or OS access.
Keep the backing storage alive while using the slice returned by `trim_start`.
Bounds checks follow the compiler's runtime-check setting.

The [consumer application](../tests/consumer/src/app/main.zeo) and
[consumer test](../tests/consumer/src/tests/core/core.zeo) exercise imports
through `std`. They use `std.text.validate` and `std.text.bytes` to make slices from
fixed byte arrays without allocation. Core and hosted package tests cover
empty inputs, unequal lengths, nonmatching bytes, and ASCII range boundaries.

See the [hosted consumer contracts](consumer-contracts.md) for output and file I/O.

## Binary integers and cursors

Import `use core.binary;` to read and write integers over caller-owned byte
storage without allocations. The `read_*_le` and `read_*_be` functions load
signed and unsigned 16-, 32-, and 64-bit integers, beginning at byte zero.
The matching `write_*` functions return the number of bytes written. A short
read returns `ReadError.UnexpectedEof`. A short write returns
`WriteError.InsufficientCapacity` and leaves the output untouched.

The `uleb128_u32_len`, `uleb128_u64_len`, `sleb128_i32_len`, and
`sleb128_i64_len` functions give the length of the shortest LEB128 encoding.
The corresponding `encode_*` functions write that encoding after checking
capacity. The `decode_*` functions return `value` and `bytes_read`, accept
valid padded encodings, and stop at the first terminating byte. An empty or
truncated input returns `UnexpectedEof`. A continuation bit or invalid unused
bits in the final byte allowed by the integer width return `VarintOverflow`.

Construct `binary.Reader::<'_>.new(bytes)` over a `Slice`. It starts at byte
zero. `position` gives the cursor offset, `len` gives the input size, and
`remaining` and `is_empty` report how much input is left. `peek_u8` and
`remaining_slice` inspect the unread bytes. `skip`,
`read_u8`, `read_bytes`, the endian reads, and the LEB128 reads advance the
cursor on success. `read_bytes` and `remaining_slice` return borrowed views.
Failed reads preserve the cursor position.

Construct `binary.Writer::<'_>.new(output)` over a `SliceMut`. Appends write
whole values or byte ranges. Insufficient capacity latches an overflow flag.
Every subsequent append also fails until `reset`, including a zero-byte append.
`attempted` counts bytes requested by all appends and saturates at the largest
`usize`. `written` and `written_slice` report the committed prefix. `capacity`
and `remaining` report total and unused bytes. `overflowed` reports the latch. `status`
returns the length of that prefix before overflow and `InsufficientCapacity`
afterward. `reset` clears the counters and overflow flag and reuses the storage.

The `patch_u32_le`, `patch_u32_be`, `patch_u64_le`, and `patch_u64_be` methods
replace bytes within the written prefix. They work even after an append has
overflowed. A range outside the written prefix returns `WriteError.InvalidOffset`
and leaves both the bytes and writer state unchanged.

## Bit arithmetic and bitsets

Import `use core.bits;` for power-of-two and alignment operations. The
`is_power_of_two_*`, `next_power_of_two_*`, `is_aligned_*`, `align_down_*`,
and `align_up_*` functions have `u32`, `u64`, and `usize` variants.
`next_power_of_two_*` rounds up inclusively, maps zero to one, and returns
`None` if the next power is out of range. Alignment requires a nonzero power
of two. An invalid alignment yields `false` from `is_aligned_*` and `None`
from either rounding function. `align_up_*` also returns `None` on overflow.

`mask_u32` and `mask_u64` set the given number of low bits. `extract_u32`
and `extract_u64` read a field at a least-significant-bit offset. The
`extract_signed_i32` and `extract_signed_i64` variants sign-extend the field,
as do `sign_extend_i32` and `sign_extend_i64` for fields at offset zero.
`insert_u32` and `insert_u64` replace the field using the low bits of the
supplied value. A field must fit the word. Zero-width fields read as zero and
leave the target unchanged on insertion, even at the end of the word.

`BitSet64.new()` starts with a zeroed word. `from_raw` and `raw` convert
between a set and its word. `BitSet::<'_>.new(words, bit_len)` takes a mutable
slice of `u64` words and returns `None` if the backing is too short. It
preserves valid bits and clears padding in the last used word. Spare words
beyond the requested length are left untouched.

Both sets provide `test`, `set`, `clear`, `toggle`, `clear_all`,
`count_ones`, `is_empty`, `first_set`, and `first_clear`. The indexed
mutation methods return `true` for a valid index. Reads and mutations return
`false` for an out-of-range index. Searches return an optional index within
the set's length. `BitSet64` also provides `union_with` and
`intersect_with`.

## Caller-backed rings

Import `use core.ring;` for fixed-capacity FIFO queues. Constructors take
an exclusive slice of initialized storage. Capacity must be a power of two
from one to 2³¹ slots. `FrameRing` requires at least eight byte slots. Invalid
capacities return `RingError.InvalidCapacity`. The queues start empty, and
`clear` discards queued entries and reuses all backing slots.

- `ByteRing::<'_>.new(bytes)` takes a mutable byte slice. `push_byte` returns
  `Full` when the ring is full, and `pop_byte` returns `None` when it is empty.
  `write`, `read`, `peek`, and `skip` return the number of bytes transferred
  or skipped. `peek` preserves the read position. `write_all` either appends
  the entire slice or returns `Full` with no bytes written.
- `FrameRing::<'_>.new(bytes)` stores each payload after a four-byte
  little-endian length. `len` and `free` report bytes, including frame headers.
  `max_frame_payload` is capacity minus four. `try_push` returns `FrameTooLarge`
  for a payload above that limit and `Full` when a frame that fits the ring
  exceeds its current free space. `next_frame_len` peeks at the next payload
  length. `try_pop` returns `Ok(None)` for an empty ring and `Ok(Some(length))`
  for a frame, including a zero-length payload. `InsufficientCapacity` preserves
  the queued frame and the contents of the destination.
- `Ring::<'_, T>.new(slots)` takes a mutable typed slice of copyable values.
  `push` returns `Full` when every slot is occupied. `pop` and `peek` return
  an optional value, and `peek` preserves the read position.

`SpscIndex` is the cursor primitive for a single producer and a single
consumer. The producer uses `head` and `slot` to locate free slots and
publishes at most `free()` slots with `commit_write`. The consumer uses
`tail` and `slot` to locate ready slots and releases at most `len()` slots
with `consume_read`. The cursors wrap as `u32` values. Their atomic loads
and stores use acquire and release ordering. A frame publishes or consumes
its header and payload together. The queue wrappers require exclusive
borrows for mutations, and `SpscIndex.reset` also requires exclusive access.

## UTF-8 text operations

`core.text` adds borrowed operations to the compiler's validated `Text` type.
Callers write `use core;` and can call the compiler's `core.text.validate` and
`core.text.bytes` primitives beside the Zeo functions in this module. All operations retain the source
storage borrow, allocate nothing, and require no OS.

| Function | Contract |
| --- | --- |
| `next_scalar(value, byte_offset)` | Returns the scalar and next byte offset, `None` at the end, or `BoundaryError.OutOfRange` / `InsideScalar` for a bad cursor. Iterate by passing the returned offset. |
| `compare(left, right)` | Lexicographic Unicode scalar order, reported as -1, 0, or 1. Valid UTF-8 byte order has the same ordering. |
| `find(value, needle)` | First matching byte offset, or `None`; an empty needle matches offset zero. |
| `trim(value)` | Borrowed Text without leading/trailing ASCII whitespace (space, tab, carriage return, line feed, form feed, vertical tab). It validates the resulting subview and returns `Result<Text, TextError>`. |
| `split_once(value, delimiter)` | Borrowed Text before the first delimiter plus optional borrowed remainder. An absent delimiter leaves the whole value in the first part; an empty delimiter produces an empty first part and the original value as remainder. |

`trim` and `split_once` use checked borrowed subslices. They do not copy text or
release the caller's storage. Their `TextError` result reflects validation of
the returned subview; for already validated input and the documented boundaries
it is not expected to fail. Full Unicode whitespace, normalization, and case
folding are outside this initial API. The Core package test covers multibyte
scalars, empty input, and invalid cursor boundaries; the independent Core
consumer checks import and lifetime behavior.

## Hex and Base64

`core.hex.encode` writes lowercase or uppercase hexadecimal bytes. Its decoder
accepts either case. Both return the number of bytes written into a caller
`SliceMut`. `encoded_len` and `decoded_len` compute storage requirements
from byte counts. An odd encoded length is invalid.

`core.base64.encode` and `decode` take a standard or URL-safe alphabet and
an explicit padded or unpadded policy. `encoded_len` sizes a byte count
and `decoded_len` validates and sizes an encoded slice. Decoding checks
alphabet, padding, and zero trailing bits. Both codecs leave the output
untouched on malformed input or insufficient capacity. [RFC 4648](https://www.rfc-editor.org/rfc/rfc4648.html)

## UTF-16LE

`core.utf16.encode` converts validated UTF-8 `Text` to little-endian UTF-16
bytes. `decode` converts little-endian UTF-16 bytes to UTF-8 bytes and
rejects an odd length or an unpaired surrogate. `encoded_len` and
`decoded_len` give exact output sizes in bytes. Conversion validates input
and capacity before writing into the caller's slice. The codec uses
explicit little-endian order and leaves U+FEFF in the text when present.
[RFC 2781](https://www.rfc-editor.org/rfc/rfc2781.html)

## Streaming JSON

`core.json_writer.buffer(output)` constructs a writer over a caller-owned
byte slice. Call `begin_object` or `begin_array`, write keys and values, and
close each open container with `end`. The writer escapes strings and keys
and inserts punctuation. It supports booleans, null, signed and unsigned
64-bit integers, and a caller-supplied number token checked against the
JSON number grammar. It accepts one root and up to 32 nested containers.
Callers choose unique object keys. [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259.html)

Each operation checks ordering and available space before modifying the
document. A failed operation leaves the accepted prefix and nesting state
available for another attempt. `finish` borrows the completed UTF-8 document.
Import the streaming module directly for allocation-free use on direct Wasm.

## Formatting into caller storage

Import `use core.fmt;` and construct `fmt.buffer(output)` over a
mutable byte slice. Write validated `Text`, ASCII bytes, Unicode scalars,
booleans, signed or unsigned integers through 64 bits, and pointer-width
integers. The integer methods default to decimal. Explicit radix methods
accept bases 2 through 36, and the hex methods support uppercase or
zero-padding when requested.

`write_f32_fixed` and `write_f64_fixed` format the exact binary input to
the requested number of decimal places, rounding halfway cases away from zero.
They handle signed zero, infinities, and NaNs. The 128-bit integer methods
require a backend that supports 128-bit integer operations.

Each write reserves enough space for the full token before changing storage.
A short buffer latches `FormatError.InsufficientCapacity` until `reset()`.
`written_slice()` still borrows the completed prefix after overflow, and
`attempted()` counts the requested bytes, saturating at the maximum `usize`.
An invalid scalar, non-ASCII byte passed to `write_ascii`, or invalid radix
returns a typed argument error without changing the buffer or its counters.
`finish()` returns a borrowed `Text` view if the buffer did not overflow.
Use the view before writing again. The `Writer` interface exposes `write_text`
for code that targets more than one sink.

Implement `Display.fmt(self: &Self, output: &mut fmt.BufWriter)` to format a
custom value. `fmt.write` invokes the implementation on an existing buffer.
`fmt.format_into` borrows a mutable slice and returns text borrowed from it.
`fmt.write_display_buffered` formats into caller scratch space before sending
the completed text to a `Writer`.

## Decimal integers

`core.decimal` parses entire `Text` inputs with `parse_u8` through `parse_u128`,
`parse_i8` through `parse_i128`, `parse_usize`, and `parse_isize`. The parsers up
to 64 bits and the pointer-width parsers also have `_slice` variants for raw bytes.
Signed parsers accept an optional leading `+` or `-`. Empty input or a sign
with no following bytes returns `Empty`. An invalid byte returns `InvalidDigit`
and a value outside the destination range returns `Overflow`. Leading zeroes
are accepted.

`parse_hex_u64` and `parse_hex_u64_slice` parse hexadecimal digits in either
case. `parse_u64_radix` and `parse_i64_radix` (and their `_slice` variants) accept
bases 2 through 36 using ASCII `0`–`9` and `a`–`z` or `A`–`Z`. These functions
consume the full input. Pass digits directly without a base prefix or
whitespace. Variable-radix parsers return `RadixError.InvalidRadix` for an
unsupported base and wrap input errors in `RadixError.Integer`.

For token scanning, `parse_u64_prefix` and `parse_i64_prefix` take a `Slice`
and a radix. They stop at the first non-digit for that radix after at least
one digit and return the value and `bytes_read`, including any sign. Overflow
within the digit run still returns an error.

`format_u128` and `format_i128` write decimal digits to a caller-owned
`SliceMut` and return the number of bytes written. They do not add a terminator
or allocate. An undersized buffer returns `InsufficientCapacity` without
modifying the buffer. A signed negative value includes its minus sign; zero is
written as `0`. The package test covers full-width bounds, overflow, invalid
input, and insufficient capacity. The independent Core consumer checks the
public import, parsing, and formatting contracts.

## Decimal floats

`core.decimal.parse_f32` and `parse_f64` accept a complete decimal `Text` value
with optional sign, fraction, and exponent. They return the nearest IEEE binary
float with ties to even. Empty, malformed or trailing input, overflow, and
underflow have explicit errors. `format_f32` and `format_f64` write the shortest
finite decimal that rounds back to the same float. They return the byte count,
do not terminate the output, and leave an undersized caller buffer unchanged.
Nonfinite input returns `FormatError.NonFinite`; signed zero is preserved.

The conversion implementation uses pinned, locale-independent C sources with
no allocation, so the public API and ownership remain in Zeo without depending
on a host C library's formatting or parsing policy. See the source provenance
in [native conversion sources](../packages/core/src/native/README.md).

## Owned byte buffers

`core.buffer` owns a growable `ByteBuffer` backed by a caller-provided fixed
allocator or an explicit hosted heap allocator. `fixed` and `heap` create an
empty buffer with a requested initial capacity. `push`, `append`, and `reserve`
grow capacity while preserving existing bytes and logical length if allocation
fails. Growth normally doubles capacity; fixed storage falls back to the exact
required size when doubling exceeds its remaining space. `view` borrows only
the initialized logical bytes, `clear` retains capacity, and `release` consumes
the owner before its allocator is ended. The caller selects the allocator.

The Core package test and an independent consumer test exercise fixed storage,
heap growth, allocation failure, preserved contents, and explicit release on
Windows x64 and WSL Linux x64.

## Vectors and UTF-8 builders

`core.vector.Vec<T>` owns typed `VectorStorage<T>`. Use `vector.heap<T>` with an
explicit heap allocator, or construct `Vec<T>` with `core.storage.fixed` for caller
owned fixed slots. The storage field is public because fixed backing arrays
cannot currently cross a Zeo function return while preserving their borrow.
`push` grows capacity as needed and returns the original item on allocation
failure. `reserve` retains existing elements on failure. `pop` transfers the
last element to the caller. `get` and `get_mut` borrow an element.
`clear<T: Copy>` resets the length to zero and retains capacity for reuse on
both fixed and heap vectors. `release<T: Copy>` clears and consumes the vector,
freeing heap backing storage even when the vector still contains elements.
The heap allocator must outlive its vectors.

Zeo's `Copy` bound excludes resource owners, borrow-carrying types, and pending
`Result` values. For any supported element type outside that bound, call `pop`
until the vector is empty and handle each returned element according to its
ownership contract. Then call `release_empty<T>` to consume the vector. It traps
if elements remain. Existing callers that use `release` on a drained non-`Copy`
vector must switch to `release_empty`.

`core.string_builder.StringBuilder` owns a byte buffer but accepts only
validated `Text` through `append`. `view` returns borrowed validated `Text`;
it may return `TextError` if the compiler's validation rejects the bytes.
`clear` retains capacity and `release` consumes the builder. Fixed and heap
constructors follow the byte buffer's allocation contract. Package and
independent consumer tests cover both hosts and multibyte UTF-8.

## Portable paths

`core.path` provides lexical helpers for UTF-8 paths with `/` separators.
`parent`, `basename`, and `extension` return borrowed `Text` views and never
consult the filesystem. Trailing separators are ignored except for the root
`/`. A bare name and `/` have no parent. The basename of `/` is `/`; an empty
path has an empty basename. A leading dot alone does not make an extension,
and a trailing dot has no extension. These functions retain the source borrow
and return `TextError` only if validating a derived subview fails.

`join(left, right, output)` writes a relative right component into a caller
`SliceMut`, inserting `/` only when needed. An absolute right component returns
`AbsoluteRight`. Insufficient capacity returns an error before writing any
bytes. The return value is the byte count without a terminator. This Core
representation is portable; hosted file operations remain responsible for
native path conversion and OS-specific normalization.

## HTTP(S) URLs

`core.url.parse` accepts absolute HTTP and HTTPS URLs and returns borrowed
scheme, host, optional numeric port, path, optional query, and optional
fragment components. The host includes brackets for an IP literal. The parser
rejects an absent host, malformed port, invalid URI characters, and malformed
percent escapes. Userinfo is not accepted. Its host syntax is lexical;
resolving a DNS name, applying IDNA, and validating an IP address belong at
the hosted networking boundary.

`core.url.format` constructs an HTTP(S) URL from those components in a caller
`SliceMut`, revalidates them, and returns the byte count without a terminator.
The output is canonical for the scheme (`http` or `https`); other components
retain their supplied spelling. `percent_encode` encodes all UTF-8 bytes except
RFC 3986 unreserved bytes, using uppercase hex. `percent_decode` writes raw
bytes, since the decoded result is not necessarily UTF-8. Both encoding
functions validate input and capacity before writing, so an error leaves the
output untouched. These functions do not allocate or access the OS.

## JSON values and bounded output

`core.json.parse` builds an owned Value tree in caller-selected storage. It
rejects duplicate keys, malformed Unicode, and configured depth and size
limits, while retaining number spelling exactly. `release` consumes the tree.
`serialize(&value, output)` writes compact JSON into a caller-provided
`SliceMut` without allocating. It escapes controls, quotes, and backslashes;
UTF-8 text and number spelling remain intact. Success returns bytes written.
On an insufficient buffer, `WriteError.written` identifies the valid prefix
already written, so callers should discard that prefix or provide a larger
buffer and retry. A missing root or excess nesting is reported separately.
