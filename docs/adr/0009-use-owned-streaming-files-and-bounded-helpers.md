# Use owned streaming files and bounded helpers

The MVP file API provides owned handles with open, read, write, seek, flush,
and explicit close. A whole-file convenience operation must take an allocator
and a maximum size. Streaming keeps large files usable without an implicit
heap, while the bounded helper handles common small-file work without hiding
unlimited allocation. Close failures remain visible and a handle cannot be
silently discarded.
