# Zeo HTTP package

This optional source package depends on hosted `zeo-std`. Its native foundation
contains pinned libcurl 8.22.0, nghttp2 1.70.0, libuv 1.52.1, and zlib 1.3.2 builds for
Windows and Linux x64 and Arm64, and Apple Silicon macOS. Windows uses
Schannel and the system trust store. Linux and macOS link a pinned OpenSSL
3.5.8 build. Linux uses `/etc/ssl` for host trust, and macOS uses SecTrust.
`http.client` exposes an owned, single-request `Client`, a configurable
`Request`, and an owned streaming `Response`. `client.open()` creates the
request owner; `client.get(move owner, url, timeout_ms)` consumes it and returns
a response. For other methods, `client.begin` (or `begin_with_ca`) consumes the
owner and returns a `Request`. Add headers before starting the transfer, call
`client.write_some` repeatedly for POST/PUT/PATCH bodies, then consume the
request with `client.finish` to obtain the response. `write_some` copies from
caller storage and reports partial progress. `client.close_request` cancels a
request and drains native callbacks.
`client.read_some(&mut response, &mut buffer)` fills caller storage and returns
zero at EOF. `client.close(move response)` cancels any unfinished transfer,
drains native callbacks, and reports a close error. `Response.status` is the
HTTP status code; `Response.version` uses libcurl's version values (2 for
HTTP/1.1, 3 for HTTP/2). Each operation returns a typed `HttpError` with a
native code. This first slice limits URLs and custom CA paths to 4095 bytes.

Only HTTPS is accepted. TLS peer and host verification are enabled, and proxy
inheritance, redirects, and decompression are disabled by default. On a
`Request`, `client.redirects(&mut request, maximum)` opts into at most 20 HTTPS
redirects, while `client.decompress(&mut request, true)` enables gzip/deflate
decoding. Cookie handling is opt-in: `client.open_cookie_jar()` creates an owned
jar, `client.cookies(&mut request, move jar)` attaches it, and
`client.close_keep_cookies(move response)` returns it for the next request.
Closing the response normally also closes an attached jar. A request may use
`client.proxy_explicit(&mut request, proxy_url)` or
`client.proxy_system(&mut request)` to inherit host proxy settings; the default
is a direct connection. These policies must be set before the transfer starts.
The optional
`get_with_ca` supplies a PEM trust file while keeping verification enabled and
can request HTTP/1.1. `begin_with_ca` provides the same trust choice for other
methods. Client certificates use `identity_pkcs12` on Linux and macOS and
`identity_store` with a `CurrentUser\\MY\\<thumbprint>` selector on Windows.
Each backend rejects the other identity form with a typed unsupported error;
the API never disables peer or host verification.

`src/native/build-native.py` fetches these upstream source tags and checks their exact
commits before compiling. Run it in a C toolchain shell on each host. On
Windows, configure MSVC first with `Invoke-Expression (& zeo env powershell)`.
The build script prints the archive hashes; review changes against
`src/native/assets.sha256` before releasing new assets. Run `python
packages/http/src/native/verify-native.py` to verify the package's committed archives.
The MSVC libcurl archive currently changes hash across repeated rebuilds;
the committed bytes are pinned, while bit-for-bit Windows rebuilds remain
unproven.

| Source | Tag | Commit |
| --- | --- | --- |
| [libuv](https://github.com/libuv/libuv/releases/tag/v1.52.1) | v1.52.1 | `1cfa32ff59c076ffb6ed735bbc8c18361558661f` |
| [nghttp2](https://github.com/nghttp2/nghttp2/releases/tag/v1.70.0) | v1.70.0 | `85e300c79fb6dbcfa9c1013215c8710c1c2cd3d2` |
| [libcurl](https://github.com/curl/curl/releases/tag/curl-8_22_0) | curl-8_22_0 | `01346829096c61b372692f6dc43ffa778c6caccd` |
| [zlib](https://github.com/madler/zlib/releases/tag/v1.3.2) | v1.3.2 | `da607da739fa6047df13e66a2af6b8bec7c2a498` |
| [OpenSSL](https://github.com/openssl/openssl/releases/tag/openssl-3.5.8) | openssl-3.5.8 | `f4dc4d58b48d346a8270183f89acf826d459b0ca` |

The package test checks that the selected host archive reports TLS, HTTP/2,
and zlib support. The standalone native consumer verifies transitive native
linking through a normal package dependency and lockfile:

```text
zeo test packages/http/package.toml --profile iteration --locked
zeo run tests/http-native-consumer/package.toml --profile iteration --locked
```

The standalone client fixture also verifies rejection by default trust,
successful HTTP/1.1 and HTTP/2 negotiation with an explicit local CA,
streamed request and response bytes (including partial writes and pause/resume
past the native buffer), standard methods and headers, timeouts, and early
close, redirect limits, opt-in gzip decoding with invalid-data errors, cookie
isolation, explicit/system CONNECT proxy selection, rejected trust roots, and
client certificate authentication. The Windows fixture imports its test
certificate into CurrentUser\\MY for the test process and removes that exact
thumbprint afterward. It
uses `h2==4.3.0` only for the local test server:

```text
uv run --with h2==4.3.0 python tests/http-fixture/serve.py zeo run tests/http-client-consumer/package.toml --target app --profile iteration --locked
```

The WASI Preview 3 backend uses `wasi:http/client@0.3.0` through the
`zeo:http/command@0.3.0` world. Select `kind = "component"`, that world, and
`wit-bindings = "native"` in the target, then provide a WIT C command entry
point through `wasi-sources`; [the independent consumer](../../tests/wasi-http-consumer/package.toml)
shows the full manifest. Run it with `zeo run --allow-net all` to grant outbound
HTTP. The backend supports verified HTTPS and explicit HTTP URLs with standard
methods through
`begin`/`header`/`write_some`/`finish`, with streamed upload and download,
stage timeouts, and early close. The request completion future remains owned
through response EOF so a successful partial write cannot silently truncate
the upload. Custom CA files, forced HTTP/1, redirects, cookies, proxies,
decompression control, and client identities return
`HttpError.native_code == -5` because the WASI HTTP host interface does not
expose those controls. The local verification command checks a 16 KB echoed
upload, the denied host grant, and component imports on Windows or WSL:

```text
python scripts/verify-wasi-http.py --zeo PATH_TO_ZEO
```

This verification reaches `https://example.com/`, so it requires internet
access. The WASI path links no libcurl or other host HTTP archives.
`python scripts/verify-wasi-http-error.py --zeo PATH_TO_ZEO` starts a local
HTTP fixture that sends five bytes and breaks its declared body length. It
checks that the guest reports a terminal body error after those bytes rather
than treating the truncated response as clean EOF.
