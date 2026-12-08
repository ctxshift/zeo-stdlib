"""Exercise a cross-thread wake and deliver shutdown events to test children."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile


def send_console_interrupt(pid: int) -> None:
    import ctypes
    from ctypes import wintypes

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetConsoleProcessList.argtypes = (ctypes.POINTER(wintypes.DWORD), wintypes.DWORD)
    kernel.GetConsoleProcessList.restype = wintypes.DWORD
    kernel.FreeConsole()
    if not kernel.AttachConsole(pid):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        members = (wintypes.DWORD * 3)()
        count = kernel.GetConsoleProcessList(members, len(members))
        if count != 2 or set(members[:count]) != {os.getpid(), pid}:
            raise RuntimeError("test child does not own an isolated console")
        if not kernel.SetConsoleCtrlHandler(None, True):
            raise ctypes.WinError(ctypes.get_last_error())
        if not kernel.GenerateConsoleCtrlEvent(0, 0):
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        kernel.FreeConsole()


def verify_signal(executable: Path, mode: str, delivered: int) -> None:
    options = {}
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        options.update(startupinfo=startup, creationflags=subprocess.CREATE_NEW_CONSOLE)
    with ThreadPoolExecutor(max_workers=1) as readers:
        with subprocess.Popen([executable, mode], stdout=subprocess.PIPE, **options) as child:
            assert child.stdout is not None
            try:
                ready = readers.submit(child.stdout.readline).result(timeout=10)
                assert ready == b"signal ready\n", ready
                if os.name == "nt":
                    subprocess.run([sys.executable, __file__, "--interrupt-child", str(child.pid)], check=True, timeout=5)
                else:
                    child.send_signal(delivered)
                assert child.wait(timeout=10) == 0, child.returncode
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    parser.add_argument("--target", choices=("host", "wasi"), default="host")
    parser.add_argument("--interrupt-child", type=int, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.interrupt_child is not None:
        send_console_interrupt(args.interrupt_child)
        return

    compiler = shutil.which(args.zeo)
    if compiler is None:
        parser.error(f"compiler not found: {args.zeo}")
    zeo = Path(compiler).resolve()
    manifest = Path(__file__).resolve().parents[1] / "tests/reactor-events/package.toml"
    if args.target == "wasi":
        subprocess.run([zeo, "run", manifest, "--target", "wasi", "--locked"], check=True, timeout=120)
        print("WASI reactor events report Unsupported")
        return
    with tempfile.TemporaryDirectory(prefix="zeo-reactor-events-") as scratch:
        executable = Path(scratch) / ("event-test.exe" if os.name == "nt" else "event-test")
        subprocess.run(
            [zeo, "build", manifest, "--target", "host", "--locked", "-o", executable],
            check=True,
            timeout=120,
        )
        subprocess.run([executable], check=True, timeout=10)
        verify_signal(executable, "interrupt", signal.SIGINT)
        if os.name != "nt":
            verify_signal(executable, "terminate", signal.SIGTERM)
    print("Cross-thread wake and shutdown event checks passed")


if __name__ == "__main__":
    main()
