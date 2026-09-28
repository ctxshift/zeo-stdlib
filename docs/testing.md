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

Core provides fallible assertions without requiring hosted services;
`std.testing` reexports them for hosted projects. A hosted project's
`package.toml` declares `std`, then the source imports that package explicitly:

```zeo
use std;

test "arithmetic" {
    try std.testing.expect(2 + 2 == 4);
    try std.testing.expect_equal_i32(4, 2 + 2);
}
```

`use std;` makes the package namespace available; it does not import all of
its members as bare names. Core declares its own `core` namespace and uses
`use core; try core.testing.expect(...)`; Core cannot depend on hosted std.
Tests inside std use `use std; try std.testing.expect(...)`. A package
dependency alone does not add an implicit source import, so a `no_std` opt-out
is unnecessary: omit the dependency and `use std;` in portable projects.

`expect` returns `Result<void, i32>`. A failed `try` reports its source location
and exits the selected test after deferred cleanup runs. `expect_equal_i32`
compares signed 32-bit values. `expect_error_code` checks a
`Result<void, i32>` for a specific error code. For typed values, implement
`core.testing.TestValue`: `same` compares shared borrows, `render` writes a
description into caller storage, and `discard` explicitly releases an owned
value. `core.testing.expect_equal::<T>(&expected, &actual)` compares without
moving either input. `expect_error::<T, E>(result, &expected_error)` consumes
the Result and invokes `discard` for either owned payload. The hosted
`std.testing` versions print expected and actual values on mismatch before
returning an error, so `zeo test` points at the failing `try` and captures the
values. Built-in `i32` and `bool` implementations are provided; applications
can implement the interface for their own types.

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
