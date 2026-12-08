"""Verify stdin byte and line reads through a live pipe."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import subprocess
import tempfile


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    parser.add_argument("--target", choices=("host", "wasi"), required=True)
    args = parser.parse_args()
    compiler = shutil.which(args.zeo)
    if compiler is None:
        parser.error(f"compiler not found: {args.zeo}")
    manifest = Path(__file__).resolve().parents[1] / "tests/console-input/package.toml"
    command = [str(Path(compiler).resolve()), "run", str(manifest), "--target", args.target, "--locked"]
    with tempfile.TemporaryFile() as stderr, ThreadPoolExecutor(max_workers=1) as readers:
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=stderr) as process:
            assert process.stdin is not None and process.stdout is not None
            try:
                process.stdin.write(b"\x00\xff")
                process.stdin.flush()
                ready = readers.submit(process.stdout.readline).result(timeout=120)
                assert ready == b"short read\n", ready
                output, _ = process.communicate(input=b"\r\n\nabcdX\nfin", timeout=30)
                assert process.returncode == 0 and not output, (process.returncode, output)
            except (AssertionError, BrokenPipeError, TimeoutError, subprocess.TimeoutExpired) as error:
                if process.poll() is None:
                    process.kill()
                process.wait()
                stderr.seek(0)
                raise AssertionError(stderr.read().decode(errors="replace")) from error
    print(f"{args.target} stdin pipe checks passed")


if __name__ == "__main__":
    main()
