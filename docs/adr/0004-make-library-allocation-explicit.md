# Make library allocation explicit

Public operations that need variable-size Zeo storage take caller-owned buffers
or an explicit allocator capability. Owning results retain the allocator needed
for release, and allocation failure is a typed result; this follows the
compiler design's allocator and ownership rules. Hosted OS, TLS, and C library
implementations may allocate internally, but those costs and dependencies must
be documented rather than presented as heap-free behavior. A convenience API
that silently grows a Zeo heap would hide resource ownership and break the
freestanding model.
