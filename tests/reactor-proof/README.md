# Reactor proof

This independent package exercises pinned libuv 1.52.1 and libcurl 8.22.0
builds through Zeo's normal `run` command. Its local fixture starts a timer,
connects and accepts a TCP socket, cancels a native operation holding a borrowed
Zeo buffer, waits for the native close callback, and then releases the buffer
and loop. The same libuv loop drives a libcurl multi request to a local HTTP/1.1
server through libcurl's socket and timer callbacks. The Zeo driver calls
`uv_run(UV_RUN_ONCE)` between task polls, so it waits for native activity
instead of spinning. The native provider allocates its loop and handles; Zeo's
task frame and borrowed buffer use caller storage.

Run `python tests/reactor-proof/build-libuv.py` and `python
tests/reactor-proof/build-libcurl.py` in a configured x64 C toolchain shell to
rebuild the bundled archives for the current host. The scripts check upstream
commits before building. Windows uses the static MSVC runtime to match Zeo's
profiles. Linux uses Release CMake builds. The small libuv header include-path
patch lets Zeo compile the shim without package-specific compiler flags. The
bundled headers and licenses come from the same source tags. This proof uses
the tested WSL distribution's `libssl-dev` 3.0.2-0ubuntu1.29 static OpenSSL
archives with fixed hashes and its copyright notice; the
published HTTP package needs first-party recipes and integrity checks for its
complete TLS dependency chain.

Then run `zeo run tests/reactor-proof/package.toml --target app --profile
iteration`. Both iteration and shipping profiles pass on Windows x64 and WSL
Linux x64. The source tags are [libuv v1.52.1](https://github.com/libuv/libuv/releases/tag/v1.52.1)
at `1cfa32ff59c076ffb6ed735bbc8c18361558661f` and
[libcurl 8.22.0](https://github.com/curl/curl/releases/tag/curl-8_22_0) at
`01346829096c61b372692f6dc43ffa778c6caccd`.

Run `python tests/reactor-proof/measure.py /path/to/zeo` in the same configured
shell to measure a fresh cache and three warm builds. On the tested hosts with
Zeo 0.2.0, iteration profile, and source on the Windows filesystem:

| Host | Fresh cache | Warm median | Native archives |
| --- | ---: | ---: | ---: |
| Windows x64 | 1.225 s | 0.359 s | 3.75 MB |
| WSL Linux x64 | 4.791 s | 4.820 s | 12.34 MB |

The Linux compiler reports native reuse disabled for this toolchain environment,
so its warm build still compiles and links. These are proof measurements, not
release budgets. The proof uses local plain HTTP/1.1; verified HTTPS, HTTP/2,
streaming responses, and package installation remain separate acceptance work.
