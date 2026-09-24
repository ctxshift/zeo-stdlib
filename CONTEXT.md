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

**Preview release**:
An immutable, versioned 0.x package publication with a documented usable
surface and migration notes when its API changes. _Avoid_: full MVP gate.

**Task scope**:
A bounded group of asynchronous tasks whose work reaches terminal completion
before their borrowed storage is released. _Avoid_: detached task.

**Native asset**:
A versioned host-specific dependency distributed with a source package and
included in a consumer's exact lock. _Avoid_: compiler runtime.
