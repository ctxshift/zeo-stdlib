# Prove libuv as the default loop backend

Status: proposed, pending Windows x64 and Linux x64 proof.

The application owns a wakeable Loop and bounded structured task scopes.
Scopes may run multiple tasks, request cancellation, and must observe terminal
completion before task frames or borrowed buffers are released. There are no
detached tasks or global scheduler. `libuv` is the proposed pinned native
reactor backend for one-shot timers, TCP, UDP, and DNS. HTTP uses libcurl's
multi interface with the same loop.

The proof must show stable Zeo task and native handle storage, callback and
cancellation drain, clean loop shutdown, and libcurl socket integration on
both hosts. It must also measure package and warm-build cost. A cancelled
operation that borrows caller storage is the key lifetime test. If this proof
fails, choose a narrower backend before publishing the default API.

`libuv` documents application-created loops, handle close callbacks, and
request cancellation; libcurl publishes a multi-interface libuv example.
These are evidence for a prototype, not proof that the Zeo ownership contract
is already satisfied.

- [libuv loop API](https://docs.libuv.org/en/v1.x/loop.html)
- [libuv handle lifetime](https://docs.libuv.org/en/v1.x/handle.html)
- [libuv request cancellation](https://docs.libuv.org/en/v1.x/request.html)
- [libcurl multi with libuv](https://curl.se/libcurl/c/multi-uv.html)
