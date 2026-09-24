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
