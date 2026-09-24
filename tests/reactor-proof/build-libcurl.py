"""Rebuild the pinned libcurl integration archive for the current x64 host."""

from hashlib import sha256
from pathlib import Path
import platform
import shutil
import subprocess


VERSION = "curl-8_22_0"
COMMIT = "01346829096c61b372692f6dc43ffa778c6caccd"
ROOT = Path(__file__).resolve().parents[2]
PROOF = Path(__file__).resolve().parent
SOURCE = ROOT / "build/vendor/curl"
HOST = {"Windows": "windows-x64", "Linux": "linux-x64"}[platform.system()]
BUILD = ROOT / "build/vendor" / f"curl-build-{HOST}"
NATIVE = PROOF / "src/native"


def run(*args: str) -> None:
    subprocess.run(args, check=True)


if platform.machine().lower() not in ("amd64", "x86_64"):
    raise SystemExit("Only x64 assets are supported")
if not SOURCE.exists():
    SOURCE.parent.mkdir(parents=True, exist_ok=True)
    run("git", "clone", "--depth", "1", "--branch", VERSION,
        "https://github.com/curl/curl.git", str(SOURCE))
actual = subprocess.check_output(
    ["git", "-C", str(SOURCE), "rev-parse", "HEAD"], text=True
).strip()
if actual != COMMIT:
    raise SystemExit(f"Unexpected libcurl commit: {actual}")

config = [
    "cmake", "-S", str(SOURCE), "-B", str(BUILD),
    "-DBUILD_CURL_EXE=OFF", "-DBUILD_SHARED_LIBS=OFF",
    "-DBUILD_STATIC_LIBS=ON", "-DBUILD_TESTING=OFF",
    "-DHTTP_ONLY=ON", "-DUSE_NGHTTP2=OFF",
    "-DCURL_ZLIB=OFF", "-DCURL_ZSTD=OFF", "-DCURL_BROTLI=OFF",
    "-DCURL_USE_LIBPSL=OFF",
]
if HOST == "windows-x64":
    config.extend(["-DCURL_USE_SCHANNEL=ON", "-DCURL_USE_OPENSSL=OFF",
                   "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                   "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW"])
else:
    config.extend(["-DCURL_USE_OPENSSL=ON", "-DCMAKE_BUILD_TYPE=Release"])
run(*config)
run("cmake", "--build", str(BUILD), "--config", "Release",
    "--target", "libcurl_static", "--parallel", "8")

include = NATIVE / "include/curl"
include.mkdir(parents=True, exist_ok=True)
for header in (SOURCE / "include/curl").glob("*.h"):
    shutil.copyfile(header, include / header.name)
shutil.copyfile(SOURCE / "COPYING", NATIVE / "LIBCURL-LICENSE")
archive = (BUILD / "lib/Release/libcurl.lib" if HOST == "windows-x64"
           else BUILD / "lib/libcurl.a")
asset_dir = NATIVE / "assets" / HOST
asset_dir.mkdir(parents=True, exist_ok=True)
shutil.copyfile(archive, asset_dir / archive.name)

# This proof uses the tested WSL system's static TLS archives. The published
# HTTP package needs independently pinned native recipes for these dependencies.
if HOST == "linux-x64":
    dependencies = {
        "libssl.a": "ba9af9601bc76fcff43131aee2c814c864549a2ada5007870f491f67bb5fb294",
        "libcrypto.a": "2ebd010f0b6a54973600e32e135e956ff43e2c6b79d7f0b25bdf5741e7f21c51",
    }
    for name, expected in dependencies.items():
        source = Path("/usr/lib/x86_64-linux-gnu") / name
        digest = sha256(source.read_bytes()).hexdigest()
        if digest != expected:
            raise SystemExit(f"Unexpected {name} hash: {digest}")
        shutil.copyfile(source, asset_dir / name)
    shutil.copyfile(Path("/usr/share/doc/libssl-dev/copyright"),
                    NATIVE / "OPENSSL-COPYRIGHT")

for asset in sorted(asset_dir.iterdir()):
    if asset.name.startswith("libcurl"):
        print(f"{HOST}: {sha256(asset.read_bytes()).hexdigest()} {asset}")
