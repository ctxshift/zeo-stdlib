# Standard library MVP gate

The gate uses the three 0.2.0 source archives built from the same committed
checkout. It initializes a fresh project outside the compiler repository,
fetches and locks the packages, then checks, tests, builds, and runs a program
that prints a line, writes and reads a temporary file, parses JSON, waits on an
async timer, and makes a timed HTTPS request with a local test CA. The program
runs in iteration and shipping profiles. The release archives are fetched from
a local registry for this measurement; the private GitHub Releases path is
verified separately by the preview smoke test.

All timings are seconds. Compiler build and native toolchain setup are outside
the measurements. Fresh install includes `zeo init`, copying the acceptance
app, and archive fetch. The edit and run measurement changes a line of source
then measures the Zeo command inside an already running HTTPS fixture. The WSL
project lives on the Windows mounted filesystem.

| Host | Fresh install | Cold build | Warm check | Edit and run | Shipping build |
| --- | ---: | ---: | ---: | ---: | ---: |
| Windows x64 target | 2 | 15 | 2 | 15 | 12 |
| Windows x64 observed | 0.638 | 8.382 | 0.621 | 8.225 | 6.732 |
| WSL Linux x64 target | 6 | 22 | 4 | 22 | 18 |
| WSL Linux x64 observed | 3.724 | 13.890 | 2.177 | 13.617 | 10.834 |

All five measurements met their targets on both hosts. Targets allow roughly
50% headroom over this initial single-run baseline; later runs should be
compared on the same machine and filesystem. The gate writes machine-readable
results under `build/mvp-gate/` on each run.

Run `python scripts/build-preview-archives.py` from a clean commit. On Windows,
run `mise run toolchain -- python PATH_TO_STDLIB/scripts/run-mvp-gate.py` from
the compiler checkout. On WSL, use Python 3.11+ and
`python3.12 scripts/run-mvp-gate.py`; `uv` supplies the local HTTP/2 fixture.
