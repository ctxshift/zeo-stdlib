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

Current `zeo test` discovers `test_*` manifest targets, each with its own
`main()`. Assertions are manual exit codes, so a failure gives a target and
exit status rather than a named assertion and source location. The intended
language feature (zeo-139) is source-level named declarations, for example:

```zeo
test "URL rejects an overflowing port" {
    try testing.expect_error(url.parse("http://a:99999999999999999999"),
        url.UrlError.InvalidPort);
}
```

`zeo test` should discover and run declarations independently, support filtering,
and report failures at the declaration and assertion site. Test declarations
should stay out of normal builds. An assertion module and owned temporary
fixtures can then live in the library (zstd-44), while the compiler remains the
runner. This needs no macro system or general `comptime` feature for discovery.

The shape follows [Zig's named test declarations](https://ziglang.org/documentation/master/#Test-Declarations)
and [Rust's per-test reporting](https://doc.rust-lang.org/rust-by-example/testing/unit_testing.html),
adapted to Zeo's explicit `Result` and ownership rules.
