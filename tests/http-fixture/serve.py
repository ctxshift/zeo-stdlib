"""Local verified TLS fixture for the Zeo HTTP consumer (HTTP/1.1 and HTTP/2)."""

import pathlib
import json
import gzip
import hashlib
import select
import os
import platform
import socket
import ssl
import subprocess
import sys
import threading
import time

from h2.config import H2Configuration
from h2.connection import H2Connection
from h2.events import DataReceived, RequestReceived, StreamEnded


HERE = pathlib.Path(__file__).resolve().parent
BODY = b"0123456789abcdef" * 2048
HTTP1_BODY = BODY * 4
GZIP_BODY = gzip.compress(BODY, mtime=0)
PROXY_CONNECTIONS = 0


def valid_upload(data: bytes, start: int) -> bool:
    return all(byte == BODY[(start + index) % len(BODY)]
               for index, byte in enumerate(data))


def http1_request(peer: ssl.SSLSocket) -> tuple[bytes, bytes, dict[bytes, bytes], bool]:
    request = b""
    while b"\r\n\r\n" not in request:
        request += peer.recv(4096)
    head, pending = request.split(b"\r\n\r\n", 1)
    method, path, _ = head.split(b"\r\n", 1)[0].split(b" ", 2)
    headers = {}
    for line in head.split(b"\r\n")[1:]:
        key, value = line.split(b":", 1)
        headers[key.lower()] = value.strip()
    if headers.get(b"expect", b"").lower() == b"100-continue":
        peer.sendall(b"HTTP/1.1 100 Continue\r\n\r\n")
    count = 0
    valid = True

    def take(n: int) -> bytes:
        nonlocal pending
        while len(pending) < n:
            pending += peer.recv(65536)
        taken, pending = pending[:n], pending[n:]
        return taken

    if headers.get(b"transfer-encoding", b"").lower() == b"chunked":
        while True:
            while b"\r\n" not in pending:
                pending += peer.recv(4096)
            line, pending = pending.split(b"\r\n", 1)
            size = int(line.split(b";", 1)[0], 16)
            if size == 0:
                take(2)
                break
            chunk = take(size + 2)[:size]
            valid = valid and valid_upload(chunk, count)
            count += size
    elif b"content-length" in headers:
        remaining = int(headers[b"content-length"])
        while remaining:
            chunk = take(min(remaining, 16384))
            valid = valid and valid_upload(chunk, count)
            count += len(chunk)
            remaining -= len(chunk)
    return method, path, headers, valid and count == 131072


def serve_one(raw: socket.socket, context: ssl.SSLContext) -> None:
    try:
        with context.wrap_socket(raw, server_side=True) as peer:
            if peer.selected_alpn_protocol() == "h2":
                connection = H2Connection(H2Configuration(client_side=False))
                connection.initiate_connection()
                peer.sendall(connection.data_to_send())
                streams: dict[int, dict] = {}
                while data := peer.recv(65536):
                    for event in connection.receive_data(data):
                        if isinstance(event, RequestReceived):
                            headers = dict(event.headers)
                            path = headers.get(b":path", b"/")
                            streams[event.stream_id] = {
                                "path": path, "method": headers.get(b":method"),
                                "headers": headers, "count": 0, "valid": True,
                            }
                        elif isinstance(event, DataReceived):
                            stream = streams[event.stream_id]
                            stream["valid"] = stream["valid"] and valid_upload(
                                event.data, stream["count"])
                            stream["count"] += len(event.data)
                            connection.acknowledge_received_data(
                                event.flow_controlled_length, event.stream_id)
                        elif isinstance(event, StreamEnded):
                            stream = streams.pop(event.stream_id)
                            path = stream["path"]
                            if path == b"/slow":
                                time.sleep(0.25)
                            valid = path != b"/echo" or (
                                stream["method"] in (b"POST", b"PUT", b"PATCH")
                                and stream["headers"].get(b"x-zeo-test") == b"yes"
                                and stream["headers"].get(b"content-type")
                                == b"application/octet-stream"
                                and stream["valid"] and stream["count"] == 131072
                            ) or (
                                stream["method"] in (b"GET", b"HEAD", b"DELETE", b"OPTIONS")
                                and stream["headers"].get(b"x-zeo-method")
                                == stream["method"]
                            )
                            status = b"200" if valid else b"400"
                            body = BODY
                            extra = []
                            if path.startswith(b"/redirect/"):
                                status = b"302"
                                body = b""
                                remaining = int(path.rsplit(b"/", 1)[1])
                                next_path = (b"/redirect/" + str(remaining - 1).encode()
                                             if remaining > 0 else b"/")
                                extra.append((b"location", b"https://localhost:"
                                              + str(peer.getsockname()[1]).encode() + next_path))
                            elif path == b"/gzip":
                                body = GZIP_BODY
                                extra.append((b"content-encoding", b"gzip"))
                            elif path == b"/bad-gzip":
                                body = b"not-gzip"
                                extra.append((b"content-encoding", b"gzip"))
                            elif path == b"/cookie/set":
                                extra.append((b"set-cookie", b"session=zeo; Path=/; Secure; HttpOnly"))
                            elif path == b"/cookie/check":
                                if b"session=zeo" not in stream["headers"].get(b"cookie", b""):
                                    status = b"400"
                            elif path.startswith(b"/proxy/check/"):
                                if PROXY_CONNECTIONS < int(path.rsplit(b"/", 1)[1]):
                                    status = b"400"
                            connection.send_headers(event.stream_id, [
                                (b":status", status),
                                (b"content-length", str(len(body)).encode()),
                                *extra,
                            ], end_stream=not body)
                            if body:
                                for offset in range(0, len(body), 16384):
                                    connection.send_data(event.stream_id,
                                                         body[offset:offset + 16384],
                                                         end_stream=offset + 16384 >= len(body))
                    peer.sendall(connection.data_to_send())
            else:
                method, path, headers, upload_valid = http1_request(peer)
                if path == b"/slow":
                    time.sleep(0.25)
                valid = path != b"/echo" or (
                    method in (b"POST", b"PUT", b"PATCH")
                    and headers.get(b"x-zeo-test") == b"yes"
                    and headers.get(b"content-type") == b"application/octet-stream"
                    and upload_valid) or (
                    method in (b"GET", b"HEAD", b"DELETE", b"OPTIONS")
                    and headers.get(b"x-zeo-method") == method)
                status = b"200 OK" if valid else b"400 Bad Request"
                body = HTTP1_BODY
                extra = b""
                if path.startswith(b"/redirect/"):
                    status = b"302 Found"
                    body = b""
                    remaining = int(path.rsplit(b"/", 1)[1])
                    next_path = (b"/redirect/" + str(remaining - 1).encode()
                                 if remaining > 0 else b"/")
                    extra = (b"Location: https://localhost:"
                             + str(peer.getsockname()[1]).encode()
                             + next_path + b"\r\n")
                elif path == b"/gzip":
                    body = gzip.compress(HTTP1_BODY, mtime=0)
                    extra = b"Content-Encoding: gzip\r\n"
                elif path == b"/bad-gzip":
                    body = b"not-gzip"
                    extra = b"Content-Encoding: gzip\r\n"
                elif path == b"/cookie/set":
                    extra = b"Set-Cookie: session=zeo; Path=/; Secure; HttpOnly\r\n"
                elif path == b"/cookie/check":
                    if b"session=zeo" not in headers.get(b"cookie", b""):
                        status = b"400 Bad Request"
                elif path.startswith(b"/proxy/check/"):
                    if PROXY_CONNECTIONS < int(path.rsplit(b"/", 1)[1]):
                        status = b"400 Bad Request"
                peer.sendall(b"HTTP/1.1 " + status + b"\r\nContent-Length: "
                             + str(len(body)).encode() + b"\r\n" + extra
                             + b"Connection: close\r\n\r\n"
                             + (b"" if method == b"HEAD" else body))
    except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError,
            ssl.SSLError, TimeoutError):
        pass


def serve_proxy(peer: socket.socket, tls_port: int) -> None:
    global PROXY_CONNECTIONS
    try:
        with peer:
            request = b""
            while b"\r\n\r\n" not in request:
                request += peer.recv(4096)
            first_line = request.split(b"\r\n", 1)[0]
            expected = b"CONNECT localhost:" + str(tls_port).encode() + b" HTTP/1.1"
            if first_line != expected:
                peer.sendall(b"HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n")
                return
            with socket.create_connection(("127.0.0.1", tls_port)) as upstream:
                PROXY_CONNECTIONS += 1
                peer.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
                while True:
                    ready, _, _ = select.select([peer, upstream], [], [], 5)
                    if not ready:
                        return
                    for source in ready:
                        data = source.recv(65536)
                        if not data:
                            return
                        (upstream if source is peer else peer).sendall(data)
    except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError,
            OSError, TimeoutError):
        pass


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: serve.py COMMAND...", file=sys.stderr)
        return 2
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(HERE / "localhost.crt", HERE / "localhost.key")
    context.set_alpn_protocols(["h2", "http/1.1"])
    mtls_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    mtls_context.load_cert_chain(HERE / "localhost.crt", HERE / "localhost.key")
    mtls_context.load_verify_locations(HERE / "client-ca.crt")
    mtls_context.verify_mode = ssl.CERT_REQUIRED
    mtls_context.set_alpn_protocols(["h2", "http/1.1"])
    with socket.socket() as listener, socket.socket() as proxy_listener, \
            socket.socket() as mtls_listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
        listener.listen(10)
        listener.settimeout(0.1)
        proxy_listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        proxy_listener.bind(("127.0.0.1", 0))
        proxy_port = proxy_listener.getsockname()[1]
        proxy_listener.listen(10)
        proxy_listener.settimeout(0.1)
        mtls_listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        mtls_listener.bind(("127.0.0.1", 0))
        mtls_port = mtls_listener.getsockname()[1]
        mtls_listener.listen(10)
        mtls_listener.settimeout(0.1)
        stop = threading.Event()

        def accept() -> None:
            while not stop.is_set():
                try:
                    peer, _ = listener.accept()
                except socket.timeout:
                    continue
                threading.Thread(target=serve_one, args=(peer, context), daemon=True).start()

        worker = threading.Thread(target=accept)
        worker.start()

        def accept_proxy() -> None:
            while not stop.is_set():
                try:
                    peer, _ = proxy_listener.accept()
                except socket.timeout:
                    continue
                threading.Thread(target=serve_proxy, args=(peer, port), daemon=True).start()

        proxy_worker = threading.Thread(target=accept_proxy)
        proxy_worker.start()

        def accept_mtls() -> None:
            while not stop.is_set():
                try:
                    peer, _ = mtls_listener.accept()
                except socket.timeout:
                    continue
                threading.Thread(target=serve_one, args=(peer, mtls_context), daemon=True).start()

        mtls_worker = threading.Thread(target=accept_mtls)
        mtls_worker.start()
        certificate_thumbprint = None
        try:
            environment = dict(os.environ)
            environment["ZSTD_HTTP_FIXTURE_PORT"] = str(port)
            environment["ZSTD_HTTP_FIXTURE_CA"] = str(HERE / "localhost.crt")
            environment["ZSTD_HTTP_PROXY_PORT"] = str(proxy_port)
            environment["ZSTD_HTTP_MTLS_PORT"] = str(mtls_port)
            environment["HTTPS_PROXY"] = f"http://127.0.0.1:{proxy_port}"
            environment["https_proxy"] = environment["HTTPS_PROXY"]
            environment["NO_PROXY"] = ""
            environment["no_proxy"] = ""
            if platform.system() == "Windows":
                cert_der = ssl.PEM_cert_to_DER_cert(
                    (HERE / "client.crt").read_text())
                candidate = hashlib.sha1(cert_der).hexdigest().upper()
                imported = subprocess.run(
                    ["certutil", "-user", "-p", "zeo-test", "-importPFX",
                     str(HERE / "client.p12"), "NoRoot"],
                    capture_output=True, text=True, check=False)
                if imported.returncode != 0:
                    raise RuntimeError(imported.stderr.strip())
                certificate_thumbprint = candidate
                environment["ZSTD_HTTP_CERT_SELECTOR"] = (
                    f"CurrentUser\\MY\\{candidate}")
            command = [arg.replace("{tls_port}", str(port))
                       .replace("{mtls_port}", str(mtls_port))
                       .replace("{proxy_port}", str(proxy_port))
                       for arg in sys.argv[1:]]
            started = time.perf_counter()
            result = subprocess.run(command, cwd=HERE.parent.parent,
                                    env=environment, check=False)
            if measure_file := os.environ.get("ZSTD_MEASURE_FILE"):
                pathlib.Path(measure_file).write_text(json.dumps({
                    "seconds": round(time.perf_counter() - started, 3),
                    "exit_code": result.returncode,
                }) + "\n")
            if result.returncode != 0:
                print(f"HTTP consumer exited {result.returncode}", file=sys.stderr)
            return result.returncode
        finally:
            try:
                if certificate_thumbprint is not None:
                    subprocess.run([
                        "certutil", "-user", "-delstore", "My",
                        certificate_thumbprint,
                    ], check=True, capture_output=True)
            finally:
                stop.set()
                worker.join(timeout=1)
                proxy_worker.join(timeout=1)
                mtls_worker.join(timeout=1)


if __name__ == "__main__":
    raise SystemExit(main())
