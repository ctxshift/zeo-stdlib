"""Verify process arguments through a native consumer and inspect its Windows imports."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zeo", required=True, type=Path)
    zeo = parser.parse_args().zeo.resolve(strict=True)
    target = ROOT / "target"
    target.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="process probe ", dir=target) as directory:
        executable = Path(directory) / ("process.exe" if os.name == "nt" else "process")
        subprocess.run(
            [zeo, "build", "tests/consumer/package.toml", "--target", "probe_process",
             "--profile", "shipping", "--locked", "-o", executable],
            cwd=ROOT, check=True, timeout=300,
        )
        arguments = [executable, "café", "", "space \t tab", 'say "hi"', "C:\\dir with space\\",
                     'x\\\\"y', "x" * 300]
        commands = [arguments]
        if os.name == "nt":
            # Exercise adjacent quotes inside a quoted argument as well as escaped quotes.
            commands.append(" ".join((subprocess.list2cmdline(arguments[:4]), '"say ""hi"""',
                                      subprocess.list2cmdline(arguments[5:]))))
        for command in commands:
            result = subprocess.run(command, env={**os.environ, "ZSTD_PROCESS_TEST": "value Ω"},
                                    timeout=30)
            if result.returncode != 37:
                raise RuntimeError(f"process consumer returned {result.returncode}, expected 37")
        if os.name == "nt":
            imports = subprocess.check_output(
                ["dumpbin", "/imports", executable], text=True, errors="replace", timeout=30,
            )
            if "shell32.dll" in imports.lower():
                raise RuntimeError(f"process consumer imported SHELL32.dll:\n{imports}")
    print("Native process argument checks passed")


if __name__ == "__main__":
    main()
