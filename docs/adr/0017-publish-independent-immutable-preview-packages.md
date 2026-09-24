# Publish independent immutable preview packages

The first release is a staged 0.x preview. `zeo-core`, `zeo-std`, and
`zeo-http` are independently versioned source packages with declared minimum
compatible Zeo compiler versions. Public APIs may break between preview
releases, with migration notes. Published source and native assets are
immutable, and consumer lockfiles pin exact content.

Zeo fetches first-party versioned source archives without a compiler checkout
or manual cache copy. `zeo init` selects a compatible `zeo-std` release for a
hosted project; applications add `zeo-http` explicitly. The pinned libcurl
backend ships as verified Windows x64 and Linux x64 assets with source,
reproducible build recipes, and integrity hashes. Native dependencies and
platform selection propagate through the package graph into normal `zeo
test`, `zeo run`, and optimized builds.

Separate releases allow library fixes without requiring compiler lockstep.
Immutable artifacts and locks keep old builds reproducible even while the
preview API changes.
