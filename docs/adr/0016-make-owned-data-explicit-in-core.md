# Make owned data explicit in Core

`zeo-core` does not require a heap. Its growable `Vec<T>`, byte buffer, UTF-8
builder, and owned JSON Value tree retain a caller-provided allocator
capability, report growth failure, and require explicit release. Core also
offers borrowed UTF-8 scalar iteration and basic compare, search, trim, and
split; checked decimal integer and float parsing; numeric formatting into
caller storage; basic UTF-8 path components; and portable duration arithmetic.

The JSON parser copies strings and number lexemes into its owned tree, rejects
duplicate keys, preserves a number's decimal spelling until an explicit
conversion, and obeys caller-set depth and size limits. Serialization writes
to a bounded writer. The HTTP(S) URL API uses RFC 3986 style components and
percent encoding; DNS-name internationalization occurs at the network
boundary. Full browser URL behavior, streaming JSON tokens, Unicode
normalization and case folding, and HashMap can follow the MVP.

These ownership and failure rules let Core run in fixed or arena storage and
also let hosted callers opt into the explicit heap allocator. Generic value
types and a general allocator/growth contract are compiler prerequisites.
