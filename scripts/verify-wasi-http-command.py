"""Verify a Zeo-only WASI HTTP command against a local server."""

import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import subprocess
from threading import Thread


PROJECT = Path(__file__).resolve().parents[1] / "tests" / "wasi-http-command-consumer"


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


def run(zeo: str, *args: str, success: bool = True) -> str:
    result = subprocess.run(
        [zeo, *args], cwd=PROJECT, text=True, capture_output=True, timeout=45
    )
    if (result.returncode == 0) != success:
        raise AssertionError(
            f"zeo {' '.join(args)} exited {result.returncode}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result.stdout + result.stderr


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    args = parser.parse_args()
    run(args.zeo, "check", "--locked", "--target", "app")
    run(args.zeo, "build", "--locked", "--target", "app")
    inspected = run(args.zeo, "component", "inspect", "build/app.wasm")
    assert "wasi:http/client@0.3.1" in inspected, inspected

    with HTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        url = f"ZEO_HTTP_PROBE_URL=http://127.0.0.1:{server.server_port}/probe"
        try:
            run(args.zeo, "run", "build/app.wasm", "--allow-env", url, success=False)
            run(args.zeo, "run", "build/app.wasm", "--allow-env", url, "--allow-net", "all")
        finally:
            server.shutdown()
            thread.join()
    print("Zeo WASI HTTP command passed with explicit network grant")


if __name__ == "__main__":
    main()
