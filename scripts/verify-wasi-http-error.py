"""Verify a response that fails after delivering its first body bytes."""

import argparse
import pathlib
import platform
import socket
import subprocess
import threading


PROJECT = pathlib.Path(__file__).resolve().parents[1] / "tests" / "wasi-http-consumer"
PORT = 18771 if platform.system() == "Linux" else 18770


def broken_response(ready: threading.Event, failures: list[Exception]) -> None:
    try:
        with socket.socket() as listener:
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            listener.bind(("127.0.0.1", PORT))
            listener.listen(1)
            listener.settimeout(10)
            ready.set()
            peer, _ = listener.accept()
            with peer:
                peer.settimeout(5)
                headers = b""
                while b"\r\n\r\n" not in headers:
                    headers += peer.recv(4096)
                peer.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 100\r\n"
                             b"Connection: close\r\n\r\nhello")
    except Exception as error:
        failures.append(error)
        ready.set()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    parser.add_argument("--profile", choices=("iteration", "shipping"), default="iteration")
    parser.add_argument("--version", choices=("0.3.0", "0.3.1"), default="0.3.0")
    args = parser.parse_args()
    zeo = args.zeo
    global PROJECT
    if args.version == "0.3.1":
        PROJECT = PROJECT.with_name("wasi-http-consumer-031")
    for args in (("check", "package.toml", "--target", "error", "--locked"),
                 ("build", "package.toml", "--target", "error", "--profile",
                  args.profile, "--locked")):
        result = subprocess.run([zeo, *args], cwd=PROJECT, text=True,
                                capture_output=True, check=False)
        assert result.returncode == 0, result.stderr
    ready = threading.Event()
    failures: list[Exception] = []
    thread = threading.Thread(target=broken_response, args=(ready, failures), daemon=True)
    thread.start()
    assert ready.wait(5), "fixture did not listen"
    assert not failures, failures
    env_name = "ZEO_TEST_WSL_PORT" if PORT == 18771 else "ZEO_TEST_WINDOWS_PORT"
    run = subprocess.run([zeo, "run", "build/error.wasm", "--allow-net", "all",
                          "--allow-env", f"{env_name}=1"],
                         cwd=PROJECT, text=True, capture_output=True,
                         timeout=15, check=False)
    thread.join(timeout=2)
    assert not failures, failures
    assert run.returncode == 0, run.stderr
    print("WASI HTTP terminal body error surfaced after five bytes")


if __name__ == "__main__":
    main()
