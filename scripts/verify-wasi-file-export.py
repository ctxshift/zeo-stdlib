"""Check that a WASI file stream works inside an async WIT export."""

import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "tests/wasi-async-file-export"


def tool_path(kind: str) -> str:
    override = os.environ.get("ZEO_WASM_TOOLCHAIN_DIR")
    if override:
        receipt = Path(override) / "selection.json"
    elif platform.system() == "Windows":
        receipt = Path(os.environ["LOCALAPPDATA"]) / "Zeo/toolchains/wasm32-wasip3/selection.json"
    else:
        receipt = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "zeo/toolchains/wasm32-wasip3/selection.json"
    return json.loads(receipt.read_text())[kind]["path"]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="zeo-wasi-file-") as directory:
        root = Path(directory)
        (root / "fixture.txt").write_bytes(b"abcde")
        artifact = root / "file.wasm"
        build = subprocess.run(
            [str(args.zeo), "build", "package.toml", "--locked", "-o", str(artifact)],
            cwd=PROJECT, text=True, capture_output=True, encoding="utf-8", timeout=120,
        )
        assert build.returncode == 0, build.stderr
        run = subprocess.run(
            [tool_path("runtime"), "run", "--invoke", "run()", "--dir", f"{root}::/input", str(artifact)],
            text=True, capture_output=True, encoding="utf-8", timeout=15,
        )
        assert run.returncode == 0, run.stderr
        assert run.stdout.strip() == "42", run.stdout
        cancellation = root / "cancel.wasm"
        compiled = subprocess.run(
            [tool_path("sdk"), "--target=wasm32-wasip3", "-ffunction-sections",
             "-Wl,--gc-sections", str(ROOT / "tests/file-stream-cancel/cancel.c"),
             "-o", str(cancellation)],
            text=True, capture_output=True, encoding="utf-8", timeout=30,
        )
        assert compiled.returncode == 0, compiled.stderr
        checked = subprocess.run(
            [tool_path("runtime"), "run", str(cancellation)],
            text=True, capture_output=True, encoding="utf-8", timeout=15,
        )
        assert checked.returncode == 0, checked.stderr
    print("WASI file stream export and cancellation callbacks passed")


if __name__ == "__main__":
    main()
