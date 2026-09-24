# MVP standard library scope

This page summarizes the accepted scope. The ADRs in [adr](adr/) explain why
the public boundaries were chosen. Public names below are module-level design
targets; exact Zeo signatures will be compiled against consumer examples
before the preview release.

## Release proof

A standalone Zeo CLI application, outside the compiler checkout, prints
lines, reads and writes files, makes a timed outbound HTTPS request, parses
and produces JSON, and uses async timers. It builds and runs on Windows x64
and Linux x64 under WSL using normal Zeo package, test, run, and optimized
build commands. Local fixtures verify networking without a public internet
dependency. Public modules also have focused tests for errors, cancellation,
resource cleanup, and size limits.

## Source packages

| Package | Public capability |
| --- | --- |
| `zeo-core` | Existing ASCII and byte helpers; UTF-8 text operations; numeric parse/format; growable vector, byte buffer, string builder; URL and path operations; JSON parse/serialize; portable duration arithmetic and assertion helpers. It requires no OS, heap, or scheduler. |
| `zeo-std` | Explicit heap allocator; console stdout/stderr; streaming files and basic filesystem operations; process arguments/environment/current directory/exit status; wall and monotonic clocks; one-shot timers; application-owned event loop and structured task scopes; TCP client/listener, UDP, DNS; secure random bytes; hosted temporary test fixtures. |
| `zeo-http` | Outbound HTTP/1.1 and HTTP/2 client with standard methods, custom headers, streaming bodies, bounded redirects, optional cookie storage, proxy selection, decompression, timeouts, and verified TLS with custom roots and client certificates. It uses a pinned libcurl backend and does not make libcurl a dependency of non-HTTP applications. |

### Core contracts

| Module | Initial operations and ownership |
| --- | --- |
| `text` | Borrowed UTF-8 scalar iteration, compare, search, trim, split. Existing validation and explicit owned-copy operations remain compiler primitives until the library can replace them safely. |
| `num` | Checked decimal integer and `f32`/`f64` parsing and formatting into caller storage; invalid input, trailing text, range error, and insufficient capacity are explicit. |
| `collections` | `Vec<T>`, owned byte buffer, and UTF-8 string builder use a retained explicit allocator capability. Growth can fail; every owner needs explicit release. |
| `url` and `path` | HTTP(S) URL parsing, construction, percent encoding, and basic UTF-8 path join/parent/basename/extension. New owned output uses caller storage. |
| `json` | Parse into an owned Value tree using an explicit allocator; reject duplicate keys, preserve number spelling until conversion, enforce caller limits, and serialize to a bounded writer. |
| `time` | Checked `Duration` arithmetic, plus RFC 3339 UTC parse/format into caller storage. |
| `testing` | Assertion helpers; the compiler's `zeo test` remains the runner. |

### Hosted contracts

| Module | Initial operations and ownership |
| --- | --- |
| `alloc` | Opt-in heap allocator with typed allocation failure and explicit release. Native provider allocations are documented. |
| `console` | Fallible stdout/stderr `print` and `println` for UTF-8 Text; numeric text comes from `num`. |
| `fs` | Owned streaming file handles with open, read/write partial and exact/all helpers, seek, flush, and consuming close. Bounded whole-file helpers take an allocator. Metadata, directory listing/create/remove, rename, and file removal share UTF-8 path rules. |
| `process` | Arguments, environment, current directory, and explicit exit status. |
| `clock` and `timer` | Monotonic Instant, UTC wall timestamp, cancellable one-shot sleep-for and sleep-until. Timeouts use monotonic deadlines. |
| `async` | Application-owned default Loop with bounded structured task scopes; completion precedes release of task frames and borrowed buffers. A pinned libuv backend is proposed, pending a two-host proof. |
| `net` | Async TCP connect/listen/accept, UDP datagrams, and DNS; sockets are explicit owners. |
| `random` | Fallible secure random-byte fill into caller storage. |
| `testing` | Owned temporary file/directory fixtures with explicit cleanup. |

### HTTP contracts

The HTTP package exposes an owned Client with explicit redirect, cookie,
proxy, decompression, timeout, and TLS configuration. Requests support
standard methods, headers, and streaming upload. Responses own their body
stream; closing or cancelling them completes native work before caller
buffers or the Client can be released. TLS verification uses host trust by
default, with explicit custom CA roots and client certificates.

Variable-size Zeo data uses caller storage or an explicit allocator; errors
and cleanup remain visible. Hosted native implementations may allocate
internally and must document that cost. The default event loop is owned by
the application. No global scheduler or implicit detached tasks are part of
the MVP.

## Compiler and packaging prerequisites

- String literals usable as validated text.
- Generic value-type declarations and a general allocator/growth contract.
- Wake registration for tasks and I/O, with stable storage through terminal
  completion; bounded multi-task scopes.
- Source-package declarations for native C assets, host selection, and
  transitive native link requirements. Ordinary `zeo test` and `zeo run` must
  work for hosted packages without consumer scripts.
- A reproducible versioned source distribution and lockfile workflow that
  installs the standard-library packages without a compiler checkout.

Each gap needs a focused compiler reproducer and cross-repository issue.

## Distribution and developer loop

The first public release is a versioned 0.x preview. APIs can change between
preview releases with migration notes; published source and native assets are
immutable and consumers pin exact content in lockfiles. `zeo init` adds a
compatible `std` release to hosted projects, while HTTP is an explicit
dependency. Zeo fetches first-party source archives; pinned native libraries
ship as verified host assets with source and build recipes.

Publish usable 0.x previews in stages. The complete acceptance application is
the final MVP gate, so an early preview can have a smaller documented surface.
Before that gate, measure fresh install, cold build, warm check, edit-and-run,
and shipping build on both hosts. Set numeric developer-loop targets from that
baseline. The default loop's libuv integration must pass a separate proof of
stable storage, cancellation drain, libcurl integration, and build cost.

## Implementation order

1. Write compiling consumer examples for each intended public module. Record
   compiler and package gaps with small reproducers in the compiler tracker.
2. Add the language and package prerequisites: string literals, generic
   value types and allocator growth, native package assets and fetching, and
   task wake/structured-scope support.
3. Implement portable text, numeric, path, URL, duration, and collection
   operations in Core, then JSON on top of its owned storage types.
4. Implement the hosted native seam and basic allocator, console, process,
   file, clock, random, and test-fixture APIs. Verify explicit cleanup and
   error cases on both hosts.
5. Prove the proposed default loop with one timer, one TCP operation, and a
   cancelled borrowed-buffer operation. Then add structured scopes, UDP,
   DNS, and the rest of the async network API.
6. Package the pinned libcurl backend, prove it shares the loop, then build
   the HTTP client surface and local TLS/HTTP/2 fixtures.
7. Publish usable 0.x previews as complete slices land, with exact locks and
   migration notes. Run the independent acceptance app on both hosts in
   iteration and shipping profiles, measure the developer loop, and set
   numeric release budgets before declaring the full MVP.

## Outside this MVP

HTTP serving, WebSockets, HTTP/3, a general public TLS API, Unicode
normalization/case folding, time-zone databases, repeating timers, HashMap,
logging, subprocess management, and detached async tasks.
