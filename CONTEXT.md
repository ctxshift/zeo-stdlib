# Zeo standard library

This project distributes reusable Zeo source packages separately from the
compiler.

## Language

**Core**:
The freestanding library package whose operations require no operating system,
heap, or scheduler. _Avoid_: runtime, platform library.

**Hosted standard library**:
The package that adds operating-system facilities and depends on Core.
_Avoid_: compiler runtime, built-ins.

**Native seam**:
A reviewed boundary where hosted Zeo code calls a small platform-specific C
implementation. _Avoid_: hidden runtime.

**MVP acceptance app**:
A standalone Zeo command-line program that exercises the released library's
console, file, HTTPS, and async timer capabilities on each supported host.
_Avoid_: unit-test fixture, compiler integration test.
