# Put the outbound HTTP client in a separate package

`zeo-http` depends on hosted `zeo-std` and uses a pinned libcurl backend for
HTTP/1.1, HTTP/2, and TLS. Its public Zeo API owns Client, Request, and
streaming Response resources. HTTP serving, WebSockets, and HTTP/3 are outside
the MVP. A console or file program does not acquire a libcurl dependency.

The client supports standard methods, custom headers, streaming upload and
download, bounded redirects, cookies, proxies, response decompression, and
timeouts. These policies are explicit in Client configuration: TLS validation
is on with system trust by default; custom CA roots and client certificates
are supported; redirects and cookie storage are opt-in; proxy selection is
explicit or explicitly inherited from the host. Closing or cancelling a
Response drains native completion before caller buffers or the Client may be
released. Native errors retain useful platform or library codes.

Building a protocol and TLS stack in Zeo now would dominate the release and
would make HTTP/2 and certificate handling the first test of a young language.
The pinned backend still requires a Zeo-owned API, native package propagation,
reproducible host assets, local TLS and HTTP/2 fixtures, and lifetime tests.
