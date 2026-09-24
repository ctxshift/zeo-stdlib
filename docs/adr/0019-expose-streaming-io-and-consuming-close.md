# Expose streaming I/O and consuming close

Files and sockets are owned resources. Streaming operations provide
`read_some` and `write_some` with explicit partial progress, plus `read_exact`
and `write_all` helpers. EOF, partial writes, cancellation, and native errors
remain observable. Whole-file reading is size-limited and takes an allocator;
ordinary I/O does not grow caller storage silently.

`close` consumes the owner and returns any close error. Even if the native
close reports failure, the public owner cannot be retried against a handle
number that the host may have reused. Async operations must complete or drain
on cancellation before their borrowed buffers or owner are released. Public
filesystem paths are validated UTF-8 Text, reject embedded NUL, and are
converted at the native boundary. Non-UTF-8 Unix filenames are outside the
MVP.

The same error vocabulary carries a typed operation failure and a native code
when useful. Basic metadata, directory listing and create/remove, rename, and
file removal follow these path and ownership rules.
