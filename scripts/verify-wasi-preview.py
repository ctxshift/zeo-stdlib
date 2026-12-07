"""Fetch the staged std archive into a fresh WASI command project."""

import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import threading


ROOT = Path(__file__).resolve().parents[1]
VERSIONS = {
    name: re.search(r'^version = "([^"]+)"$',
                    (ROOT / "packages" / name / "package.toml").read_text(), re.MULTILINE).group(1)
    for name in ("core", "std")
}


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", type=Path, required=True)
    parser.add_argument("--published", action="store_true")
    parser.add_argument("--core-archive", type=Path,
                        default=ROOT / f"build/releases/zeo-core-{VERSIONS['core']}.tar.gz")
    parser.add_argument("--std-archive", type=Path,
                        default=ROOT / f"build/releases/zeo-std-{VERSIONS['std']}.tar.gz")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="zeo-wasi-preview-") as directory:
        base = Path(directory)
        registry = base / "registry"
        project = base / "project"
        if not args.published:
            for name, version, archive in (
                ("zeo-core", VERSIONS["core"], args.core_archive),
                ("zeo-std", VERSIONS["std"], args.std_archive),
            ):
                destination = registry / "zeo" / name / f"{version}.tar.gz"
                destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(archive, destination)
        subprocess.run([str(args.zeo), "init", str(project), "--template",
                        "wasi-command"], check=True)
        manifest = project / "package.toml"
        template_manifest, replacements = re.subn(
            r'(^std = \{[^\n]*package = "zeo-std", version = ")[^"]+',
            lambda match: f'{match[1]}{VERSIONS["std"]}',
            manifest.read_text(),
            flags=re.MULTILINE,
        )
        if replacements != 1:
            raise RuntimeError("Expected one versioned zeo-std dependency in the WASI template")
        manifest.write_text(template_manifest)
        runner = (ROOT / "tests/wasi-std-consumer/src/tests/runner/runner.zeo").read_text()
        app = project / "src/app/main.zeo"
        runner = runner.replace("use std;\n", "", 1).replace(
            "use std.reactor as reactor;\n", "", 1)
        app.write_text(app.read_text().replace(
            "use std;\n", "use std;\nuse std.reactor as reactor;\n", 1) + "\n" + runner)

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

        if args.published:
            run("fetch", "package.toml", "--github-repo", "ctxshift/zeo-stdlib")
        else:
            with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
                worker = threading.Thread(target=server.serve_forever)
                worker.start()
                try:
                    run("fetch", "package.toml", "--registry-url",
                        f"http://127.0.0.1:{server.server_port}")
                finally:
                    server.shutdown()
                    worker.join()
        assert "Hello from Zeo WASI!" in run("run", "--locked")
        assert "3 passed; 0 failed" in run("test", "--locked")
        run("build", "--profile", "shipping", "--locked")
        print("WASI std preview fetch, run, test, and shipping build passed")


if __name__ == "__main__":
    main()
