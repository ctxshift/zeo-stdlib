# Zeo standard library MVP specification

## Problem Statement

A developer can create a standalone Zeo project, but the language does not yet
offer the everyday library facilities needed to build a useful hosted program.
Printing, files, clocks, async I/O, networking, and HTTP require compiler
checkout knowledge, manual native setup, or application-specific bindings.
Portable code also lacks the owned collections, text, number, URL, and JSON
operations needed to connect those facilities. A developer cannot yet install
a versioned standard library, use normal Zeo commands, and ship the same app on
Windows x64 and Linux x64 under WSL.

## Solution

Publish independent, versioned Zeo source packages for freestanding Core,
hosted standard-library services, and an optional outbound HTTP client. Public
Zeo APIs use explicit ownership, allocation, failure, and cleanup. Hosted
operations cross a small reviewed native seam. Provide an application-owned
default event loop with bounded task scopes, and package pinned native
dependencies so consumers use ordinary Zeo commands.

Deliver usable 0.x previews in stages. The full MVP is complete when a fresh
standalone command-line application installs locked packages, prints lines,
reads and writes files, handles JSON, performs a timed HTTPS request, and uses
async timers on both supported hosts. Its tests and optimized build must also
work outside the compiler checkout. Measure the developer loop on both hosts
and set numeric targets from those baselines before the final MVP gate.

## User Stories

1. As a new Zeo developer, I want a hosted project to start with a compatible standard-library dependency, so that I can use basic services immediately.
2. As a new Zeo developer, I want to add HTTP only when I need it, so that a console app does not carry the HTTP native dependency.
3. As a package consumer, I want Zeo to fetch versioned source packages, so that I do not need a compiler checkout or manual cache copying.
4. As a package consumer, I want exact source and native content pinned in a lockfile, so that an existing build remains reproducible.
5. As a package consumer, I want published versions to remain immutable, so that a locked build does not change unexpectedly.
6. As a package consumer, I want the library to declare its minimum compatible compiler version, so that incompatibility is diagnosed before a confusing build failure.
7. As a preview user, I want migration notes when an API changes, so that I can update between 0.x releases.
8. As a freestanding developer, I want Core to need no OS, heap, or scheduler, so that I can use its portable operations on constrained targets.
9. As a text-processing developer, I want validated UTF-8 scalar iteration, compare, search, trim, and split, so that I can handle ordinary text without inventing these operations.
10. As a numeric-data developer, I want checked decimal integer and float parsing, so that invalid input and overflow are explicit.
11. As a console developer, I want decimal integers and floats formatted into caller storage, so that output does not allocate silently.
12. As a collection user, I want a growable vector with an explicit allocator, so that I can choose fixed, arena, or hosted storage.
13. As a binary-data user, I want an owned byte buffer, so that I can assemble variable-size data and release it explicitly.
14. As a text producer, I want a UTF-8 builder, so that I can construct validated text while handling growth failure.
15. As a Core user, I want allocation failure and release to be visible, so that resource costs stay under application control.
16. As a path user, I want join, parent, basename, and extension helpers for UTF-8 paths, so that I can manipulate components without host-specific file calls.
17. As an HTTP caller, I want to parse and construct HTTP(S) URLs and percent-encode components, so that I can avoid brittle string surgery.
18. As a JSON caller, I want parsing into an owned Value tree, so that the input buffer can be released after parsing.
19. As a JSON caller, I want duplicate keys rejected and number spelling preserved until conversion, so that ambiguous or imprecise data is not silently accepted.
20. As a JSON caller, I want caller-set depth and size limits, so that untrusted input cannot grow storage without a bound.
21. As a JSON producer, I want serialization into a bounded writer, so that output capacity and failure are explicit.
22. As a time user, I want checked Duration arithmetic and RFC 3339 UTC conversion, so that intervals and timestamps can be exchanged safely.
23. As a CLI author, I want fallible stdout and stderr print and println for UTF-8 Text, so that I can report normal output and errors.
24. As a CLI author, I want arguments, environment values, current directory, and explicit exit status, so that the app can participate in shell workflows.
25. As a hosted developer, I want an opt-in heap allocator, so that I can use growable Core values when fixed storage is unsuitable.
26. As a hosted developer, I want secure random bytes filled into my buffer, so that I can obtain OS entropy without an implicit allocation.
27. As a file user, I want owned file handles with open, read, write, seek, flush, and close, so that resource lifetime is explicit.
28. As a stream user, I want partial read and write operations plus exact and all helpers, so that EOF and short progress cannot be mistaken for completion.
29. As a file user, I want a size-limited whole-file helper with an allocator, so that convenient reads still have an explicit memory bound.
30. As a file user, I want metadata, directory listing and creation/removal, rename, and file removal, so that I can manage a basic project filesystem.
31. As a file user, I want validated UTF-8 paths with host conversion at the native seam, so that path behavior is predictable across Windows and Linux.
32. As a resource owner, I want close to consume the owner and report errors, so that a failed native close cannot tempt me to retry a reused handle.
33. As a developer handling failures, I want typed errors with useful native codes, so that I can choose a recovery or show an actionable message.
34. As an async developer, I want an application-owned wakeable Loop, so that timers and I/O make progress without busy polling or a global scheduler.
35. As an async developer, I want bounded task scopes, so that concurrent tasks finish or cancel before their borrowed storage is released.
36. As a timer user, I want cancellable one-shot sleep-for and sleep-until, so that I can schedule work and enforce deadlines.
37. As a time user, I want monotonic Instant and UTC wall time kept distinct, so that elapsed-time and calendar-time calculations use the right clock.
38. As a TCP client author, I want async connect and streaming I/O, so that I can build network clients without custom FFI.
39. As a TCP server author, I want bind, listen, and accept, so that I can run a simple local service.
40. As a UDP user, I want basic datagram send and receive, so that I can use connectionless transport.
41. As a network caller, I want DNS lookup, timeouts, cancellation, and typed errors, so that network failures remain observable.
42. As an HTTP caller, I want HTTP/1.1 and HTTP/2 requests with standard methods and custom headers, so that I can access ordinary web APIs.
43. As an HTTP caller, I want streaming upload and download, so that bodies need not fit entirely in memory.
44. As an HTTP caller, I want explicit redirect, cookie, proxy, and decompression policies, so that client behavior is predictable and configurable.
45. As an HTTPS caller, I want verified system trust by default with optional custom CA roots and client certificates, so that I can reach public and private services safely.
46. As an HTTP caller, I want explicit timeouts and an owned streaming Response, so that cancellation and close finish native work before my buffers are released.
47. As a test author, I want assertion helpers and owned temporary files and directories, so that tests can express expectations and clean up fixtures.
48. As a test author, I want Zeo's existing test runner to run library and consumer tests, so that I do not need another runner.
49. As a library user, I want normal check, test, run, and optimized build commands to carry native dependencies, so that the install and edit loop needs no custom link script.
50. As a release reviewer, I want a standalone acceptance app to pass on Windows x64 and WSL Linux x64, so that the capabilities work together outside the compiler repo.
51. As a release reviewer, I want fresh-install, cold-build, warm-check, edit-and-run, and shipping-build measurements, so that the preview's developer experience has evidence and targets.

## Implementation Decisions

- Keep Core, hosted standard library, and outbound HTTP as separate source packages. Core has no OS, required heap, or scheduler dependency; hosted services depend on Core; HTTP is opt-in.
- Implement public behavior predominantly in Zeo. Put host operations behind a small reviewed native seam rather than compiler-specific library behavior.
- Keep Zeo storage explicit: variable-size public values use caller storage or a retained allocator capability; growth can fail and owned values require release. Document native-provider allocations separately.
- Use borrowed validated UTF-8 Text at public text boundaries. File paths reject embedded NUL and convert at the native seam; non-UTF-8 Unix filenames are outside the MVP.
- Provide checked numeric conversions, caller-buffer formatting, basic UTF-8 text and path helpers, HTTP(S)-focused RFC 3986 URL behavior, and RFC 3339 UTC conversion.
- Make JSON parsing own copied strings and decimal number lexemes; reject duplicate object keys and enforce caller limits. Serialize through a bounded writer.
- Use owned file and socket resources, partial and complete I/O operations, and consuming close that reports a native error. Cancellation drains before borrowed buffers are released.
- Use application-owned wakeable event-loop and bounded task scopes. A pinned libuv backend is proposed, conditional on a Windows and Linux proof of stable storage, cancellation drain, shutdown, libcurl integration, and build cost.
- Use a pinned libcurl backend for the outbound HTTP/1.1 and HTTP/2 client. Zeo owns its public Client, Request, Response, resource, and policy contracts. TLS verification is on by default; redirects and cookie storage are opt-in; proxies are explicit or explicitly inherited.
- Publish immutable 0.x previews with independent library versions, compiler compatibility declarations, exact locks, migration notes, and first-party fetchable source archives. Supply verified host-native assets with source and reproducible build recipes.
- Track compiler prerequisites in the compiler project: usable string literals, generic value types and allocator growth, wakeable async scopes, package-native asset propagation, and source fetch/lock. Minimal consumer reproducers establish each gap.
- Set numeric developer-loop budgets only after measuring the supported hosts. An early usable preview may have a smaller documented surface; the independent acceptance app is the final MVP gate.

## Testing Decisions

- Prefer the highest existing seam: an independent consumer application using normal package resolution, check, test, run, and optimized build commands. It must run from outside the compiler checkout on both supported hosts.
- Exercise Core through its public source-package tests and an external consumer, following the existing ASCII and byte module tests. Assert observable values and errors, not internal algorithms or generated C.
- Exercise hosted APIs through the existing Zeo test runner and consumer commands. Use owned temporary fixtures and verify output bytes, file EOF and partial progress, cleanup, path errors, allocator failure, and native error reporting.
- Exercise the Loop with local timer, TCP, UDP, and DNS fixtures. Cancellation tests must retain and then safely release borrowed storage only after terminal completion. Run the libuv proof on both hosts before accepting it as the default.
- Exercise HTTP against local HTTP/1.1, HTTP/2, and TLS fixtures. Test request methods and headers, streaming in both directions, redirect/cookie/proxy/decompression choices, custom roots, client certificates, timeouts, and Response close/cancellation. Normal release tests must not depend on public internet availability.
- Exercise JSON with valid, invalid, duplicate-key, exact-number, Unicode escape, depth-limit, and size-limit inputs. Round trips must prove the public contract without assuming a particular parser strategy.
- Verify native package assets through clean locked installs, integrity failures, and ordinary build commands on Windows x64 and WSL Linux x64. The compiler's own build remains independent of this repository.
- At the final gate, measure fresh install, cold build, warm check, edit-and-run, and shipping build on both hosts, set numeric targets from the baseline, and record whether the targets are met.

## Out of Scope

HTTP serving, WebSockets, HTTP/3, and a general public TLS API; a browser-wide
WHATWG URL implementation; Unicode normalization and case folding; a time-zone
database or local-calendar API; repeating timers; HashMap; deterministic PRNG;
logging and subprocess management; detached async tasks; non-UTF-8 Unix path
names; and a separate test runner.

## Further Notes

Exact public Zeo signatures are established with compiling consumer examples
before each preview, rather than guessed in this spec. The default event-loop
backend remains proposed until its two-host proof passes. Each staged preview
documents its delivered surface, compatible compiler, and migration steps;
the complete module set and independent acceptance app define the MVP.
