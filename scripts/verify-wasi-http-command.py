"""Verify a Zeo-only WASI HTTP command against a local server."""

import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer, SimpleHTTPRequestHandler
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from threading import Thread


PROJECT = Path(__file__).resolve().parents[1] / "tests" / "wasi-http-command-consumer"
VERSIONS = {
    name: re.search(r'^version = "([^"]+)"$',
                    (PROJECT.parents[1] / "packages" / name / "package.toml").read_text(),
                    re.MULTILINE).group(1)
    for name in ("core", "std", "http")
}


class Handler(BaseHTTPRequestHandler):
    def do_GET(self) -> None:
        if self.path != "/probe":
            self.send_error(404)
            return
        body = b"zeo-ok"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, _format: str, *_args: object) -> None:
        pass


def run(zeo: str, project: Path, *args: str, success: bool = True) -> str:
    result = subprocess.run(
        [zeo, *args], cwd=project, text=True, capture_output=True, timeout=45
    )
    if (result.returncode == 0) != success:
        raise AssertionError(
            f"zeo {' '.join(args)} exited {result.returncode}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result.stdout + result.stderr


def verify(zeo: str, project: Path) -> None:
    run(zeo, project, "check", "--locked", "--target", "app")
    run(zeo, project, "build", "--locked", "--target", "app")
    inspected = run(zeo, project, "component", "inspect", "build/app.wasm")
    assert "wasi:http/client@0.3.1" in inspected, inspected
    missing_url = subprocess.run(
        [zeo, "run", "build/app.wasm", "--allow-net", "all"],
        cwd=project, text=True, capture_output=True, timeout=45,
    )
    assert missing_url.returncode == 9, missing_url.stderr
    assert "HTTP command failed" not in missing_url.stderr, missing_url.stderr
    assert "backtrace" not in missing_url.stderr, missing_url.stderr

    with HTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        url = f"ZEO_HTTP_PROBE_URL=http://127.0.0.1:{server.server_port}/probe"
        try:
            denied = run(zeo, project, "run", "build/app.wasm", "--allow-env", url, success=False)
            assert "pass --allow-net all to grant outbound HTTP" in denied, denied
            run(zeo, project, "run", "build/app.wasm", "--allow-env", url, "--allow-net", "all")
        finally:
            server.shutdown()
            thread.join()
    print("Zeo WASI HTTP command passed with explicit network grant")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--archives", type=Path)
    source.add_argument("--published", action="store_true")
    args = parser.parse_args()
    if not args.archives and not args.published:
        verify(args.zeo, PROJECT)
        return

    with tempfile.TemporaryDirectory(prefix="zeo-http-command-") as directory:
        base = Path(directory)
        project = base / "project"
        app = project / "src/app"
        app.mkdir(parents=True)
        shutil.copyfile(PROJECT / "src/app/main.zeo", app / "main.zeo")
        (project / "package.toml").write_text(
            'manifest-version = 1\n[package]\nname = "http-command-preview"\n'
            'version = "0.1.0"\nsource-root = "src"\n[dependencies]\n'
            f'http = {{ registry = "zeo", package = "zeo-http", version = "{VERSIONS["http"]}" }}\n'
            f'std = {{ registry = "zeo", package = "zeo-std", version = "{VERSIONS["std"]}" }}\n'
            '[targets.app]\nkind = "component"\nroot-module = "app"\n'
            'world = "zeo:http/command@0.3.1"\nwit-bindings = "native"\n'
        )
        if args.published:
            run(args.zeo, project, "fetch", "package.toml", "--github-repo", "ctxshift/zeo-stdlib")
        else:
            registry = base / "registry"
            for name in ("core", "std", "http"):
                version = VERSIONS[name]
                archive = args.archives / f"zeo-{name}-{version}.tar.gz"
                destination = registry / "zeo" / f"zeo-{name}" / f"{version}.tar.gz"
                destination.parent.mkdir(parents=True)
                shutil.copyfile(archive, destination)

            class Registry(SimpleHTTPRequestHandler):
                def __init__(self, *positional: object, **keywords: object) -> None:
                    super().__init__(*positional, directory=str(registry), **keywords)

                def log_message(self, _format: str, *_args: object) -> None:
                    pass

            with HTTPServer(("127.0.0.1", 0), Registry) as server:
                thread = Thread(target=server.serve_forever, daemon=True)
                thread.start()
                try:
                    run(args.zeo, project, "fetch", "package.toml", "--registry-url",
                        f"http://127.0.0.1:{server.server_port}")
                finally:
                    server.shutdown()
                    thread.join()
        verify(args.zeo, project)


if __name__ == "__main__":
    main()
