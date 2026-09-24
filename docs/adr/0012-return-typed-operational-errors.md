# Return typed operational errors with useful native codes

Fallible hosted operations return typed `Result` errors. Errors retain a
platform code where it helps diagnosis while presenting portable categories
for common handling; cancellation and failed close are observable outcomes.
The native code is diagnostic data, not a cross-platform decision key.
Panicking or silently discarding these failures would undermine Zeo's
explicit resource and error model.
