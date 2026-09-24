# Library code and test ergonomics

The September 2026 developer review found four recurring sources of friction.

## Source organization

Library files now use their module names (`url.zeo`, `file.zeo`, and so on)
instead of repeated `value.zeo` names. Imports remain module based, so callers
do not need to change import paths.

## Numeric values

URL component permissions now use an enum rather than `0`, `1`, and `2`.
Protocol separators, UTF-8 thresholds, and decimal limits have named values.
Growable buffers and bounded file reads use checked arithmetic instead of a
hardcoded 64-bit maximum. Stack buffer sizes still appear as literals in array
types and repeat initializers because Zeo currently rejects named constants in
those positions.

Two compiler features would make the remaining code simpler:

- **Byte character literals** (zeo-141): `b'/'`, `b'0'`, and escaped bytes should
  have type `u8`. ASCII comparisons would read as characters instead of decimal
  codes or long tables of named statics.
- **Compile-time constants** (zeo-142): immutable module constants and local
  constant expressions should work in `[u8; capacity]` and `[0; capacity]`.
  This would let one named capacity govern allocation, bounds, and storage.

## Function size and exclusive slices

URL parsing now separates scheme, authority, and port handling. Formatting
separates validation and capacity calculation from writing. The writer is still
72 lines: `SliceMut` cannot be passed to several helper calls because the first
call consumes the exclusive slice. Safe, sequential reborrowing (zeo-143)
would allow small write helpers while preserving alias checks.

## Tests

`zeo test` discovers short same-file tests, paired `_test.zeo` unit suites,
and explicit integration targets. Core supplies fallible assertion functions:

```zeo
use core;

test "URL rejects an overflowing port" {
    try core.testing.expect(1 + 1 == 2);
}
```

The compiler reports a failing `try` site after deferred cleanup. Test
declarations stay out of normal builds. Core owns assertions, hosted std
reexports them and will provide owned temporary fixtures, and the compiler
remains the runner. The current typed helpers and limits are documented in
[testing.md](testing.md), along with the package layout and private-access
conformance fixture.

The shape follows [Zig's named test declarations](https://ziglang.org/documentation/master/#Test-Declarations)
and [Rust's per-test reporting](https://doc.rust-lang.org/rust-by-example/testing/unit_testing.html),
adapted to Zeo's explicit `Result` and ownership rules.
