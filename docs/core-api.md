# Initial portable core API

`zeo-core` contains the implementations. `zeo-std` exposes the same functions
under its `ascii` and `bytes` modules so a hosted consumer can depend on one
package. The implementations are Zeo source and require no OS, heap, scheduler,
or native library.

| Function | Contract |
| --- | --- |
| `ascii.is_digit(byte: u8) -> bool` | True for ASCII `0` through `9` only. |
| `ascii.to_lower(byte: u8) -> u8` | Converts ASCII `A` through `Z`; returns every other byte unchanged. |
| `bytes.equal(left: Slice, right: Slice) -> bool` | Compares lengths and every byte, including zero bytes. |
| `bytes.starts_with(value: Slice, prefix: Slice) -> bool` | True if the prefix is no longer than the value and its bytes match; an empty prefix always matches. |

All four functions are total for valid arguments. They do not allocate, return
errors, own resources, or access the OS. `Slice` is the compiler-provided
immutable borrowed byte view. The caller keeps its backing storage alive; the
functions retain no reference after returning. Bounds checks follow the
compiler's runtime-check setting. The compiler also provides `Result`,
`Option`, `mem`, `text`, and ownership primitives; this package does not copy
those facilities.

The [consumer application](../tests/consumer/src/app/main.zeo) and
[consumer test](../tests/consumer/src/tests/core/main.zeo) exercise imports
through `std`. They use `text.validate` and `text.bytes` to make slices from
fixed byte arrays without allocation. Core and hosted package tests cover
empty inputs, unequal lengths, nonmatching bytes, and ASCII range boundaries.

Hosted output and file input are still pending. Their public error, ownership,
and cleanup contracts will be fixed before native shims are introduced.
