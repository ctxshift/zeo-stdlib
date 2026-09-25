# Format numbers into caller storage

The MVP formats decimal integers and `f32`/`f64` values into caller-provided
byte storage and reports insufficient capacity. Formatting does not silently
allocate or depend on locale. This supplies numeric console output without
committing to a format-string language or hidden string builder.

For float conversion, use pinned source implementations with exact decimal
rounding and no allocation or locale state. The Core package compiles those C
sources alongside its Zeo API. A direct Zeo implementation was tried but lost
significant digits near the maximum `f64` value; the source shim keeps the
portable Core contract while the language's numeric facilities develop.
