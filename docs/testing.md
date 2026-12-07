# Testing stdlib packages

Keep a short unit test in its implementation file and put a larger suite in an
exactly paired `<stem>_test.zeo` sibling. The sibling can use private helpers
from `<stem>.zeo`; it cannot use another file's private declarations. Core uses
[an in-file ASCII test](../packages/core/src/ascii/ascii.zeo) and
[paired decimal tests](../packages/core/src/decimal/decimal_test.zeo). std and
HTTP use the same layout for their private console writer and HTTP method
mapping. Named tests and sidecars are excluded from ordinary builds.

The remaining `src/tests/` modules are integration tests declared with
`integration-test = true` in each package manifest. They import only public
module APIs. The [consumer tests](../tests/consumer/package.toml) stay in their
own package, so they exercise the published boundary. The
[conformance fixture](../tests/testing-conformance/package.toml) checks that a
consumer cannot call Core's private `digit_count` helper.

Core provides zero-allocation assertions for hosted tests and freestanding
Wasm. `core.testing` works with both `wasm32-freestanding` and
`wasm64-freestanding` on the `direct-wasm` backend, including object emission.
It requires only the `core` dependency. Hosted projects can declare `std` in
`package.toml` and import it to use the same assertion APIs.

```zeo
use std;

test "arithmetic" {
    try std.testing.expect(2 + 2 == 4);
    try std.testing.expect_eq_i32(4, 2 + 2);
}
```

`use std;` makes the package namespace available; it does not import all of
its members as bare names. Core declares its own `core` namespace and uses
`use core; try core.testing.expect(...)`; Core cannot depend on hosted std.
Tests inside std use `use std; try std.testing.expect(...)`. A package
dependency alone does not add an implicit source import, so a `no_std` opt-out
is unnecessary: omit the dependency and `use std;` in portable projects.

Assertions return `Result<void, i32>`, with `Result.Err(1)` on failure. A
failed `try` reports its source location and exits the selected test after
deferred cleanup runs.

- `expect(condition)` checks a boolean condition.
- `expect_eq::<T>(&expected, &actual)` and `expect_ne::<T>(&unexpected, &actual)`
  compare borrowed values using `TestValue.same`.
- `expect_eq_*` and `expect_ne_*` take scalars by value. Suffixes are `bool`,
  `u8`, `u16`, `u32`, `u64`, `usize`, `i8`, `i16`, `i32`, `i64`, and
  `isize`.
- `expect_eq_bytes` and `expect_ne_bytes` compare exact lengths and bytes,
  including embedded zero bytes. `expect_eq_text` and `expect_ne_text` compare
  exact UTF-8 encodings. `expect_eq_slice::<T>` and `expect_ne_slice::<T>` use
  the slice lengths and compare each pair of elements via `TestValue.same`.
- `expect_error_code` checks a `Result<void, i32>` for a specific code.
  `expect_error::<T, E>(result, &expected_error)` consumes the result and
  calls `TestValue.discard` on its payload.

`expect_equal` and `expect_equal_i32` remain available for existing tests.
`core.testing.TestValue` is implemented for all the scalar types listed
above. `render` writes decimal text or the literals `true` and `false`
into caller storage and returns the number of bytes written. An undersized
buffer stays unchanged and yields zero. Applications can implement `same`,
`render`, and `discard` for custom values. Their `discard` implementation
explicitly releases an owned value where needed.

The hosted `std.testing.expect_eq` and `expect_ne` functions, their scalar
variants, and `expect_error` print value diagnostics on failure. For bytes and
typed slices, equality failures report either both lengths or the first
differing index and its values. Inequality failures report the shared length.
Each `TestValue` diagnostic renders into a fixed 128-byte stack buffer without
allocating, printing `<value unavailable>` if `render` returns zero. Text
assertions print the full UTF-8 values. `zeo test` captures these diagnostics
from stderr and reports the location of the failing `try`.

Library tests use fallible assertions so deferred cleanup runs on failure.
Helpers with a different error type return a checked result to their named
test, which calls `try core.testing.expect` or `try std.testing.expect` at the test
boundary. Bare `test.expect` is a compile error; use the fallible package helper.

From the repository root, run `zeo test packages/core/package.toml --list` to
see names such as `decimal::decimal_test::decimal digit count stays private to
its pair`. Use `--filter "decimal digit count"` for one case or `--target
test_core` for an integration target. Run `zeo check PACKAGE/package.toml
--target TARGET` for compiler diagnostics. Test executables and cache data go
under each package's `build/tests/` directory.

A failed test reports its name, the failing source location and excerpt,
captured output, and the final pass/fail count. `try` preserves deferred
cleanup and reports the propagated i32 error code. The conformance fixture
checks that a deferred console write appears in the captured output even when
the assertion fails. To verify failure formatting and the public-only boundary on
Windows and WSL, run `python scripts/verify-testing.py --zeo PATH_TO_ZEO`
after configuring the native C toolchain.

Executable targets named `test_*` continue to work as integration tests.
New integration targets may use any name with `integration-test = true` and a
root module distinct from implementation targets. When migrating an old test
into a sidecar, remove its self-import (`use decimal as numbers`, for example)
and call declarations directly. Keep cross-package tests external.

Hosted `std.testing.temp_file()` and `temp_directory()` return owned fixture
resources in the system temporary directory. `fixture_path(&fixture, &mut
buffer)` copies the UTF-8 path into caller storage, reporting the required
capacity if it is too small. `release_fixture(move fixture)` consumes the
resource and removes the empty directory or file, including when removal
fails. Tests can inspect the path after release using their copied bytes to
confirm cleanup. A directory must be emptied before release; a native removal
error is returned if it is not. Zeo owns the fixture path buffer and its
cleanup; the native seam only creates and removes the OS object. Allocation
failure is reported as `FixtureErrorKind.Allocation`.
