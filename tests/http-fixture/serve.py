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
from h2.events import RequestReceived


HERE = pathlib.Path(__file__).resolve().parent
BODY = b"0123456789abcdef" * 2048
HTTP1_BODY = BODY * 4


def serve_one(raw: socket.socket, context: ssl.SSLContext) -> None:
    try:
        with context.wrap_socket(raw, server_side=True) as peer:
            if peer.selected_alpn_protocol() == "h2":
                connection = H2Connection(H2Configuration(client_side=False))
                connection.initiate_connection()
                peer.sendall(connection.data_to_send())
                while data := peer.recv(65536):
                    for event in connection.receive_data(data):
                        if isinstance(event, RequestReceived):
                            path = dict(event.headers).get(b":path", b"/")
                            if path == b"/slow":
                                time.sleep(0.25)
                            connection.send_headers(event.stream_id, [
                                (b":status", b"200"),
                                (b"content-length", str(len(BODY)).encode()),
                            ])
                            connection.send_data(event.stream_id, BODY[:16384])
                            connection.send_data(event.stream_id, BODY[16384:], end_stream=True)
                            peer.sendall(connection.data_to_send())
                    peer.sendall(connection.data_to_send())
            else:
                request = b""
                while b"\r\n\r\n" not in request:
                    request += peer.recv(4096)
                if request.startswith(b"GET /slow "):
                    time.sleep(0.25)
                peer.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: "
                             + str(len(HTTP1_BODY)).encode()
                             + b"\r\nConnection: close\r\n\r\n" + HTTP1_BODY)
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
