# Release through measured staged previews

Publish usable 0.x previews as capabilities land. The final MVP gate is an
independent application that prints lines, uses files, performs a timed HTTPS
request with JSON, and exercises async timers on Windows x64 and Linux x64
under WSL. It must install versioned packages and use normal Zeo commands
without compiler-checkout paths or hand-written native link steps.

Before declaring the MVP, measure fresh install, cold build, warm check,
edit-and-run, and shipping build on both hosts. Set numeric developer-loop
targets from those baselines. Local HTTP/TLS fixtures and focused failure,
resource-lifetime, cancellation, and size-limit cases make the acceptance
proof repeatable. Each preview publishes compatible compiler requirements and
migration notes. The full acceptance app, not the first preview, establishes
that the promised library surface works together.
