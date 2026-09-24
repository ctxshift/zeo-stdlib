# Assertions in named Zeo tests

The compiler discovers and runs each named `test` declaration. Core provides
fallible assertions without requiring hosted services; `std.testing` reexports
them for hosted projects.

```zeo
use core.testing as testing;

test "arithmetic" {
    try testing.expect(2 + 2 == 4);
    try testing.expect_equal_i32(4, 2 + 2);
}
```

`expect` returns `Result<void, i32>`. A failed `try` reports its source location
and exits the selected test after deferred cleanup runs. `expect_equal_i32`
compares signed 32-bit values. `expect_error_code` checks a
`Result<void, i32>` for a specific error code. Generic equality and typed
error comparisons await a value comparison contract that can handle borrowed
and owned Zeo values without silently discarding resources.

The earlier compiler builtin `test.expect` still works, but it exits the
process immediately when the condition is false, bypassing deferred cleanup.
New tests should use the fallible library function.

Hosted temporary fixtures are planned separately from these Core assertions.
