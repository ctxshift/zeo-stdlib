# Include necessary language and runtime prerequisites in the MVP

The MVP may require compiler and runtime changes as the library is built.
At adoption, string literals and wakeable async I/O were known gaps; a user-facing
`println("hello")` and timed HTTPS operation cannot be considered complete
while those gaps remain. Track each required change in the compiler repository
with a reproducer, while keeping the standard library source and its release
gate in this repository. Narrowing the library to only what the current
bootstrap can express would leave the required acceptance app out of reach.
