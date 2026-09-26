"""Build and exercise a locked WASI HTTP service on the current host."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import pathlib
import socket
import subprocess
import time
import urllib.error
import urllib.request


PROJECT = pathlib.Path(__file__).resolve().parents[1] / "tests" / "wasi-http-service-consumer"


def run(zeo: str, *args: str) -> str:
    result = subprocess.run([zeo, *args], cwd=PROJECT, text=True,
                            capture_output=True, check=False)
    if result.returncode:
        raise AssertionError(f"zeo {' '.join(args)} failed:\n{result.stderr}")
    return result.stdout + result.stderr


def free_ports() -> tuple[int, int]:
    with socket.socket() as service, socket.socket() as shutdown:
        service.bind(("127.0.0.1", 0))
        shutdown.bind(("127.0.0.1", 0))
        return service.getsockname()[1], shutdown.getsockname()[1]


def check_request(port: int, post: bool = False) -> None:
    request = urllib.request.Request(f"http://127.0.0.1:{port}/hello")
    if post:
        request.data = b"a" * 131072
        request.add_header("X-Zeo-Test", "yes")
    with urllib.request.urlopen(request, timeout=15) as response:
        assert response.status == 200
        assert response.headers["Content-Type"] == "text/plain"
        assert response.read() == b"ok\n"


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    parser.add_argument("--profile", choices=("iteration", "shipping"), default="iteration")
    parser.add_argument("--version", choices=("0.3.0", "0.3.1"), default="0.3.0")
    args = parser.parse_args()
    zeo = args.zeo
    global PROJECT
    if args.version == "0.3.1":
        PROJECT = PROJECT.with_name("wasi-http-service-consumer-031")
    run(zeo, "check", "package.toml", "--target", "app", "--locked")
    run(zeo, "build", "package.toml", "--target", "app", "--profile",
        args.profile, "--locked")
    imports = run(zeo, "component", "inspect", "package.toml", "--target", "app")
    assert f"wasi:http/handler@{args.version}" in imports, imports
    assert f"wasi:http/client@{args.version}" not in imports, imports
    port, stop_port = free_ports()
    server = subprocess.Popen(
        [zeo, "serve", "build/app.wasm", "--addr", f"127.0.0.1:{port}",
         "--shutdown-addr", f"127.0.0.1:{stop_port}"],
        cwd=PROJECT, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    try:
        for _ in range(100):
            if server.poll() is not None:
                raise AssertionError(f"service exited: {server.communicate()}")
            try:
                with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                    break
            except OSError:
                time.sleep(0.1)
        else:
            raise AssertionError("service did not listen")
        check_request(port)
        check_request(port, post=True)
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/large", timeout=15) as response:
            assert response.status == 200
            assert response.read() == b"ok\n" + b"z" * 131072
        with ThreadPoolExecutor(max_workers=8) as pool:
            list(pool.map(lambda i: check_request(port, post=i % 2 == 0), range(24)))
        try:
            urllib.request.urlopen(f"http://127.0.0.1:{port}/wrong", timeout=5)
            raise AssertionError("invalid route succeeded")
        except urllib.error.HTTPError as error:
            assert error.code == 500, error.code
        with socket.create_connection(("127.0.0.1", port), timeout=5) as peer:
            peer.sendall(b"POST /hello HTTP/1.1\r\nHost: localhost\r\n"
                         b"X-Zeo-Test: yes\r\nContent-Length: 131072\r\n\r\na")
        with socket.create_connection(("127.0.0.1", port), timeout=5) as peer:
            peer.sendall(b"GET /large HTTP/1.1\r\nHost: localhost\r\n\r\n")
            assert peer.recv(64)
        check_request(port)
    finally:
        try:
            with socket.create_connection(("127.0.0.1", stop_port), timeout=2):
                pass
        except OSError:
            server.terminate()
        try:
            _, stderr = server.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            server.kill()
            _, stderr = server.communicate()
        if server.returncode != 0:
            raise AssertionError(f"service exit {server.returncode}:\n{stderr}")
    print("WASI HTTP service GET/POST, streaming, concurrency, and cancellation passed")


if __name__ == "__main__":
    main()
