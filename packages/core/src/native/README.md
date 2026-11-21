# Decimal conversion source provenance

Core's public decimal API is written in Zeo. Its C shim calls these pinned,
allocation-free, locale-independent source implementations:

- `ffc.h`: `kolemannix/ffc.h` at
  `965d4db45d03365b4c852ab34f4d5b08b53bc7b3`, licensed under the included
  MIT, Apache 2.0, and Boost 1.0 texts. The wrapper uses the exact `f32` and
  `f64` parsing functions and requires full input consumption. The two public
  double-parser wrappers use ordinary external definitions so strict C11
  callers can link them while the implementation helpers stay private.
- `ryu/`: `ulfjack/ryu` at
  `4c0618b0e44f7ef027ebae05d2cc7812048f7c8f`, licensed here under Boost
  1.0. The wrapper uses the bounded shortest-format functions. Include paths
  were adjusted for this package, and the allocating convenience entry points
  were removed.

The shim writes to local fixed storage and copies into caller storage only after
checking capacity. No host locale, OS service, heap allocation, or prebuilt
native library is used.
