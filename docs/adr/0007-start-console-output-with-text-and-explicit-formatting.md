# Start console output with Text and explicit formatting

The MVP exposes stdout and stderr `print` and `println` operations for UTF-8
`Text`, plus explicit number-to-text formatting. A format-string or interpolation
engine is deferred: it would require settling a much larger grammar, generic
argument model, and allocation policy before ordinary diagnostic output works.
String literals are a compiler prerequisite for the expected
`println("hello")` experience.
