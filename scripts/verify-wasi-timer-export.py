"""Verify that a std timer wakes a WIT async export without a guest pump."""

import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "tests/wasi-async-timer-export"


def runtime() -> str:
    override = os.environ.get("ZEO_WASM_TOOLCHAIN_DIR")
    if override:
        receipt = Path(override) / "selection.json"
    elif platform.system() == "Windows":
        receipt = Path(os.environ["LOCALAPPDATA"]) / "Zeo/toolchains/wasm32-wasip3/selection.json"
    else:
        receipt = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "zeo/toolchains/wasm32-wasip3/selection.json"
    return json.loads(receipt.read_text())["runtime"]["path"]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="zeo-wasi-timer-") as directory:
        artifact = Path(directory) / "timer.wasm"
        build = subprocess.run([str(args.zeo), "build", "package.toml", "-o",
                                str(artifact)], cwd=PROJECT, text=True,
                               capture_output=True, encoding="utf-8")
        assert build.returncode == 0, build.stderr
        for function in ("run", "cancel"):
            run = subprocess.run([runtime(), "run", "--invoke", f"{function}()",
                                  str(artifact)], text=True, capture_output=True,
                                 encoding="utf-8", timeout=15)
            assert run.returncode == 0, run.stderr
            assert run.stdout.strip() == "42", run.stdout
    print("WASI std concurrent timers and cancellation woke through host callbacks")


if __name__ == "__main__":
    main()
