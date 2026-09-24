"""Local verified TLS fixture for the Zeo HTTP consumer (HTTP/1.1 and HTTP/2)."""

import pathlib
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
                            connection.send_headers(event.stream_id, [
                                (b":status", status),
                                (b"content-length", str(len(BODY)).encode()),
                            ])
                            connection.send_data(event.stream_id, BODY[:16384])
                            connection.send_data(event.stream_id, BODY[16384:], end_stream=True)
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
                peer.sendall(b"HTTP/1.1 " + status + b"\r\nContent-Length: "
                             + str(len(HTTP1_BODY)).encode()
                             + b"\r\nConnection: close\r\n\r\n"
                             + (b"" if method == b"HEAD" else HTTP1_BODY))
    except (BrokenPipeError, ConnectionResetError, ssl.SSLError, TimeoutError):
        pass


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: serve.py COMMAND...", file=sys.stderr)
        return 2
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(HERE / "localhost.crt", HERE / "localhost.key")
    context.set_alpn_protocols(["h2", "http/1.1"])
    with socket.socket() as listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
        listener.listen(10)
        listener.settimeout(0.1)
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
        try:
            import os
            environment = dict(os.environ)
            environment["ZSTD_HTTP_FIXTURE_PORT"] = str(port)
            result = subprocess.run(sys.argv[1:], cwd=HERE.parent.parent,
                                    env=environment, check=False)
            if result.returncode != 0:
                print(f"HTTP consumer exited {result.returncode}", file=sys.stderr)
            return result.returncode
        finally:
            stop.set()
            worker.join(timeout=1)


if __name__ == "__main__":
    raise SystemExit(main())
