"""Fetch the staged std archive into a fresh WASI command project."""

import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading


ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", type=Path, required=True)
    parser.add_argument("--core-archive", type=Path,
                        default=ROOT / "build/releases/zeo-core-0.2.1.tar.gz")
    parser.add_argument("--std-archive", type=Path,
                        default=ROOT / "build/releases/zeo-std-0.2.1.tar.gz")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="zeo-wasi-preview-") as directory:
        base = Path(directory)
        registry = base / "registry"
        project = base / "project"
        (project / "src/app").mkdir(parents=True)
        for name, version, archive in (
            ("zeo-core", "0.2.1", args.core_archive),
            ("zeo-std", "0.2.1", args.std_archive),
        ):
            destination = registry / "zeo" / name / f"{version}.tar.gz"
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(archive, destination)
        (project / "package.toml").write_text(
            'manifest-version = 1\n[package]\nname = "wasi-preview"\n'
            'version = "0.1.0"\nsource-root = "src"\n'
            '[dependencies]\nstd = { registry = "zeo", '
            'package = "zeo-std", version = "0.2.1" }\n'
            '[targets.app]\nkind = "component"\nroot-module = "app"\n'
            'world = "wasi:cli/command@0.3.0"\n', encoding="utf-8",
        )
        (project / "src/app/main.zeo").write_text(
            'use std;\nfn main() -> i32 {\n'
            '    match std.console.println("WASI preview works") {\n'
            '        Result.Ok => { return 0; }\n'
            '        Result.Err(_) => { return 1; }\n'
            '    }\n}\n'
            'test "std preview" { try std.testing.expect(true); }\n',
            encoding="utf-8",
        )

        class Handler(SimpleHTTPRequestHandler):
            def __init__(self, *positional, **keywords):
                super().__init__(*positional, directory=str(registry), **keywords)

            def log_message(self, _format, *_args):
                pass

        def run(*arguments: str) -> str:
            result = subprocess.run([str(args.zeo), *arguments], cwd=project,
                                    text=True, capture_output=True, encoding="utf-8")
            if result.returncode:
                raise RuntimeError(f"zeo {' '.join(arguments)}: {result.stderr}\n{result.stdout}")
            return result.stdout

        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
            worker = threading.Thread(target=server.serve_forever)
            worker.start()
            try:
                run("fetch", "package.toml", "--registry-url",
                    f"http://127.0.0.1:{server.server_port}")
            finally:
                server.shutdown()
                worker.join()
        assert "WASI preview works" in run("run", "--locked")
        assert "1 passed; 0 failed" in run("test", "--locked")
        run("build", "--profile", "shipping", "--locked")
        print("WASI std preview fetch, run, test, and shipping build passed")


if __name__ == "__main__":
    main()
