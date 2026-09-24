# Zeo HTTP package

This optional source package depends on hosted `zeo-std`. Its native foundation
contains pinned libcurl 8.22.0, nghttp2 1.70.0, and libuv 1.52.1 builds for
Windows x64 and WSL Linux x64. Windows uses Schannel and the system trust store.
Linux uses a pinned OpenSSL 3.5.8 static build and `/etc/ssl` for host trust.
The public Client, Request, and streaming Response API is still being built.

`build-native.py` fetches these upstream source tags and checks their exact
commits before compiling. Run it in a C toolchain shell on each host. On
Windows, configure MSVC first with `Invoke-Expression (& zeo env powershell)`.
The build script prints the archive hashes; review changes against
`native-assets.sha256` before releasing new assets. Run `python
packages/http/verify-native.py` to verify the package's committed archives.
The MSVC libcurl archive currently changes hash across repeated rebuilds;
the committed bytes are pinned, while bit-for-bit Windows rebuilds remain
unproven.

| Source | Tag | Commit |
| --- | --- | --- |
| [libuv](https://github.com/libuv/libuv/releases/tag/v1.52.1) | v1.52.1 | `1cfa32ff59c076ffb6ed735bbc8c18361558661f` |
| [nghttp2](https://github.com/nghttp2/nghttp2/releases/tag/v1.70.0) | v1.70.0 | `85e300c79fb6dbcfa9c1013215c8710c1c2cd3d2` |
| [libcurl](https://github.com/curl/curl/releases/tag/curl-8_22_0) | curl-8_22_0 | `01346829096c61b372692f6dc43ffa778c6caccd` |
| [OpenSSL](https://github.com/openssl/openssl/releases/tag/openssl-3.5.8) | openssl-3.5.8 | `f4dc4d58b48d346a8270183f89acf826d459b0ca` |

The package test checks that the selected host archive reports both TLS and
HTTP/2 support. The standalone native consumer verifies transitive native
linking through a normal package dependency and lockfile:

```text
zeo test packages/http/package.toml --profile iteration --locked
zeo run tests/http-native-consumer/package.toml --profile iteration --locked
```
