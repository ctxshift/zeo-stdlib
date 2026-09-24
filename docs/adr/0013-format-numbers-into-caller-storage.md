# Format numbers into caller storage

The MVP formats decimal integers and `f32`/`f64` values into caller-provided
byte storage and reports insufficient capacity. Formatting does not silently
allocate or depend on locale. This supplies numeric console output without
committing to a format-string language or hidden string builder.
