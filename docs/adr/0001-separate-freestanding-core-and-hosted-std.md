# Keep Core freestanding and hosted facilities separate

Zeo's library is distributed as source independently of the compiler. `zeo-core`
contains portable operations with no OS, heap, or scheduler dependency;
`zeo-std` depends on Core and owns hosted facilities behind reviewed native
seams. This keeps Core usable for embedded programs while allowing hosted
programs to opt into console, file, network, and time services. A single
package with conditional platform behavior would make the freestanding promise
harder to verify and let host dependencies leak into portable APIs.
