"""Measure fresh-cache and warm Zeo builds of the native reactor proof."""

import json
from pathlib import Path
import platform
import statistics
import subprocess
import sys
from time import perf_counter
from uuid import uuid4


COMPILER = Path(sys.argv[1]).resolve()
ROOT = Path(__file__).resolve().parent
HOST = {"Windows": "windows-x64", "Linux": "linux-x64"}[platform.system()]
OUTPUT = ROOT / "build/measure" / HOST / ("app.exe" if HOST == "windows-x64" else "app")
CACHE = ROOT / "build/measure" / HOST / f"cache-{uuid4().hex}"
OUTPUT.parent.mkdir(parents=True, exist_ok=True)

command = [str(COMPILER), "build", str(ROOT / "package.toml"),
           "-o", str(OUTPUT), "--target", "app", "--profile", "iteration",
           "--cache-dir", str(CACHE)]
durations = []
for _ in range(4):
    start = perf_counter()
    result = subprocess.run(command, capture_output=True, text=True)
    durations.append(round(perf_counter() - start, 3))
    if result.returncode:
        sys.stderr.write(result.stderr)
        raise SystemExit(result.returncode)

print(json.dumps({"host": HOST, "cold_seconds": durations[0],
                  "warm_seconds": durations[1:],
                  "warm_median_seconds": statistics.median(durations[1:]),
                  "native_archive_bytes": sum(
                      path.stat().st_size for path in (ROOT / "src/native/assets" / HOST).iterdir()
                      if path.is_file())}, indent=2))
