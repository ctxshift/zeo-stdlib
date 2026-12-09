"""Rebuild the pinned std libuv asset for the current host."""

from hashlib import sha256
from pathlib import Path
import platform
import shutil
import subprocess


VERSION = "v1.52.1"
COMMIT = "1cfa32ff59c076ffb6ed735bbc8c18361558661f"
ROOT = Path(__file__).resolve().parents[4]
SOURCE = ROOT / "build/vendor/libuv"
machine = platform.machine().lower()
HOST = {
    ("Windows", "amd64"): "windows-x64",
    ("Windows", "x86_64"): "windows-x64",
    ("Windows", "arm64"): "windows-arm64",
    ("Windows", "aarch64"): "windows-arm64",
    ("Linux", "x86_64"): "linux-x64",
    ("Linux", "amd64"): "linux-x64",
    ("Linux", "aarch64"): "linux-arm64",
    ("Linux", "arm64"): "linux-arm64",
    ("Darwin", "arm64"): "macos-arm64",
}.get((platform.system(), machine))
if HOST is None:
    raise SystemExit(f"Unsupported libuv host: {platform.system()} {machine}")
BUILD = ROOT / "build/vendor" / f"libuv-build-{HOST}"
NATIVE = Path(__file__).resolve().parent


def run(*args: str) -> None:
    subprocess.run(args, check=True)


if not SOURCE.exists():
    SOURCE.parent.mkdir(parents=True, exist_ok=True)
    run("git", "clone", "--depth", "1", "--branch", VERSION,
        "https://github.com/libuv/libuv.git", str(SOURCE))

actual = subprocess.check_output(
    ["git", "-C", str(SOURCE), "rev-parse", "HEAD"], text=True
).strip()
if actual != COMMIT:
    raise SystemExit(f"Unexpected libuv commit: {actual}")

config = [
    "cmake", "-S", str(SOURCE), "-B", str(BUILD),
    "-DLIBUV_BUILD_SHARED=OFF", "-DLIBUV_BUILD_TESTS=OFF",
    "-DBUILD_TESTING=OFF", "-DENABLE_CLANG_TIDY=OFF",
]
if HOST.startswith("windows-"):
    config.extend(["-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                   "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW"])
    if HOST == "windows-arm64":
        config.extend(["-A", "ARM64"])
else:
    config.append("-DCMAKE_BUILD_TYPE=Release")
    if HOST == "macos-arm64":
        config.extend(["-DCMAKE_OSX_ARCHITECTURES=arm64",
                       "-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0",
                       "-DCMAKE_C_ARCHIVE_CREATE=/usr/bin/libtool -static -D -o <TARGET> <OBJECTS>",
                       "-DCMAKE_C_ARCHIVE_FINISH=:"])
run(*config)
run("cmake", "--build", str(BUILD), "--config", "Release",
    "--target", "uv_a", "--parallel", "8")

include = NATIVE
shutil.copyfile(SOURCE / "include/uv.h", include / "uv.h")
shutil.copytree(SOURCE / "include/uv", include / "uv", dirs_exist_ok=True)
for name in ("unix.h", "win.h"):
    header = include / "uv" / name
    content = header.read_text()
    for sibling in ("threadpool.h", "tree.h", "linux.h", "os390.h",
                    "posix.h", "aix.h", "sunos.h", "darwin.h", "bsd.h"):
        content = content.replace(f'"uv/{sibling}"', f'"{sibling}"')
    header.write_text(content)
shutil.copyfile(SOURCE / "LICENSE", NATIVE / "LIBUV-LICENSE")

archive = (BUILD / "Release/libuv.lib" if HOST.startswith("windows-")
           else BUILD / "libuv.a")
asset = NATIVE / "assets" / HOST / archive.name
asset.parent.mkdir(parents=True, exist_ok=True)
shutil.copyfile(archive, asset)
print(f"{HOST}: {sha256(asset.read_bytes()).hexdigest()} {asset}")
