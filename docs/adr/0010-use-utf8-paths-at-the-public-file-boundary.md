# Use UTF-8 paths at the public file boundary

MVP file operations accept validated UTF-8 `Text` paths and convert them at
the native boundary. This aligns paths with Zeo's existing text model and
avoids exposing platform-specific path types in ordinary code. Unix filenames
that are not valid UTF-8 are outside the MVP; the library must report an
encoding or conversion failure instead of replacing bytes or opening a
different file. Embedded zero bytes are rejected. A future lossless
native-path API may add that capability.
