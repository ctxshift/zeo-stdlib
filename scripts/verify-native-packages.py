"""Run the native stdlib release tests with a supplied Zeo compiler."""

import argparse
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


def run(*args: str | Path, timeout: int = 360) -> None:
    print(subprocess.list2cmdline(map(str, args)), flush=True)
    subprocess.run(args, cwd=ROOT, check=True, timeout=timeout)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zeo", required=True, type=Path)
    parser.add_argument("--wasi", action="store_true")
    parser.add_argument("--archives-dir", type=Path,
                        help="verify existing release archives instead of rebuilding them")
    args = parser.parse_args()
    zeo = args.zeo.resolve(strict=True)

    run(zeo, "fmt", "packages", "--check")
    run(zeo, "fmt", "tests", "--check")
    for manifest in (
        "packages/core/package.toml",
        "packages/std/package.toml",
        "packages/http/package.toml",
        "tests/core-consumer/package.toml",
        "tests/consumer/package.toml",
        "tests/freestanding-core-consumer/package.toml",
    ):
        run(zeo, "test", manifest, "--profile", "iteration", "--locked")
    for test in ("verify-testing.py", "verify-freestanding-core.py", "verify-reactor-events.py",
                 "verify-process.py", "verify-subprocess.py"):
        run(sys.executable, f"scripts/{test}", "--zeo", zeo)
    run(sys.executable, "scripts/verify-console-input.py", "--zeo", zeo, "--target", "host")
    run(zeo, "run", "tests/http-native-consumer/package.toml", "--profile", "iteration", "--locked")
    run(
        sys.executable, "tests/http-fixture/serve.py",
        zeo, "run", "tests/http-client-consumer/package.toml",
        "--target", "app", "--profile", "iteration", "--locked",
    )
    archives = args.archives_dir
    if archives is None:
        run(sys.executable, "scripts/build-preview-archives.py")
        archives = ROOT / "build/releases"
    smoke = (sys.executable, "scripts/ci-release.py", "smoke-local", "--zeo", zeo,
             "--archives-dir", archives)
    run(*smoke, "--packages", "core")
    run(*smoke, "--packages", "core,std,http", "--include-http")

    if args.wasi:
        run(zeo, "setup", "wasm")
        run(zeo, "doctor", "wasm")
        run(zeo, "test", "tests/wasi-core-consumer/package.toml", "--target", "app", "--locked")
        run(zeo, "run", "tests/subprocess-consumer/package.toml", "--target", "wasi", "--locked")
        run(sys.executable, "scripts/verify-wasi-std.py", "--zeo", zeo, timeout=900)


if __name__ == "__main__":
    main()
