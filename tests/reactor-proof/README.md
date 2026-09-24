# Reactor proof

This independent package exercises a pinned libuv 1.52.1 build through Zeo's
normal `run` command. Its local fixture starts a timer, connects and accepts a
TCP socket, cancels a native operation holding a borrowed Zeo buffer, waits for
the native close callback, and then releases the buffer and loop. The Zeo driver
calls `uv_run(UV_RUN_ONCE)` between task polls, so it waits for native activity
instead of spinning. The native provider allocates its loop and handles; Zeo's
task frame and borrowed buffer use caller storage.

Run `python tests/reactor-proof/build-libuv.py` in a configured x64 C toolchain
shell to reproduce the bundled archive for the current host. The script checks
the upstream libuv commit before building. Windows uses the static MSVC runtime
to match Zeo's iteration profile. Linux uses a Release CMake build. The small
header include-path patch lets Zeo compile the shim without package-specific
compiler flags. The bundled headers and license come from the same source tag.

Then run `zeo run tests/reactor-proof/package.toml --target app --profile
iteration`. The source is [libuv v1.52.1](https://github.com/libuv/libuv/releases/tag/v1.52.1)
at commit `1cfa32ff59c076ffb6ed735bbc8c18361558661f`.
