"""Build the pinned HTTP native assets for the current host."""

from hashlib import sha256
import os
from pathlib import Path
import platform
import shutil
import subprocess


PACKAGE = Path(__file__).resolve().parents[2]
ROOT = PACKAGE.parents[1]
SYSTEM = platform.system()
MACHINE = platform.machine().lower()
ARCH = {"amd64": "x64", "x86_64": "x64", "aarch64": "arm64", "arm64": "arm64"}.get(MACHINE)
OS = {"Windows": "windows", "Linux": "linux", "Darwin": "macos"}.get(SYSTEM)
HOST = f"{OS}-{ARCH}"
OPENSSL_TARGET = {
    "linux-x64": "linux-x86_64",
    "linux-arm64": "linux-aarch64",
    "macos-arm64": "darwin64-arm64-cc",
}
WINDOWS = HOST in ("windows-x64", "windows-arm64")
if not WINDOWS and HOST not in OPENSSL_TARGET:
    raise SystemExit(f"Unsupported HTTP asset host: {SYSTEM} {MACHINE}")
VENDOR = ROOT / "build/vendor" / f"http-{HOST}"
NATIVE = PACKAGE / "src/native"
ASSETS = NATIVE / "assets" / HOST
SOURCES = {
    "libuv": ("https://github.com/libuv/libuv.git", "v1.52.1",
              "1cfa32ff59c076ffb6ed735bbc8c18361558661f"),
    "nghttp2": ("https://github.com/nghttp2/nghttp2.git", "v1.70.0",
                "85e300c79fb6dbcfa9c1013215c8710c1c2cd3d2"),
    "curl": ("https://github.com/curl/curl.git", "curl-8_22_0",
             "01346829096c61b372692f6dc43ffa778c6caccd"),
    "zlib": ("https://github.com/madler/zlib.git", "v1.3.2",
             "da607da739fa6047df13e66a2af6b8bec7c2a498"),
}
if not WINDOWS:
    SOURCES["openssl"] = (
        "https://github.com/openssl/openssl.git", "openssl-3.5.8",
        "f4dc4d58b48d346a8270183f89acf826d459b0ca")


def run(*args: str, cwd: Path | None = None) -> None:
    subprocess.run(args, cwd=cwd, check=True)


def source(name: str) -> Path:
    url, tag, commit = SOURCES[name]
    path = VENDOR / name
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        run("git", "clone", "--depth", "1", "--branch", tag, url, str(path))
    actual = subprocess.check_output(
        ["git", "-C", str(path), "rev-parse", "HEAD"], text=True
    ).strip()
    if actual != commit:
        raise SystemExit(f"Unexpected {name} commit: {actual}")
    return path


cmake_platform = []
if HOST == "windows-arm64":
    cmake_platform = ["-A", "ARM64"]
elif HOST == "macos-arm64":
    os.environ.setdefault("MACOSX_DEPLOYMENT_TARGET", "11.0")
    cmake_platform = [
        "-DCMAKE_OSX_ARCHITECTURES=arm64",
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0",
    ]

ASSETS.mkdir(parents=True, exist_ok=True)
uv = source("libuv")
nghttp2 = source("nghttp2")
curl = source("curl")
zlib = source("zlib")

uv_build = VENDOR / "libuv-build"
uv_options = ["-DLIBUV_BUILD_SHARED=OFF", "-DLIBUV_BUILD_TESTS=OFF",
              "-DBUILD_TESTING=OFF", "-DENABLE_CLANG_TIDY=OFF"]
if WINDOWS:
    uv_options += ["-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                   "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW"]
else:
    uv_options += ["-DCMAKE_BUILD_TYPE=Release"]
if not (uv_build / "CMakeCache.txt").exists():
    run("cmake", "-S", str(uv), "-B", str(uv_build), *cmake_platform, *uv_options)
run("cmake", "--build", str(uv_build), "--config", "Release",
    "--target", "uv_a", "--parallel", "8")

ng_build = VENDOR / "nghttp2-build"
ng_options = ["-DENABLE_LIB_ONLY=ON", "-DBUILD_SHARED_LIBS=OFF",
              "-DBUILD_STATIC_LIBS=ON", "-DBUILD_TESTING=OFF", "-DENABLE_DOC=OFF"]
if WINDOWS:
    ng_options += ["-DENABLE_STATIC_CRT=ON"]
else:
    ng_options += ["-DCMAKE_BUILD_TYPE=Release"]
if not (ng_build / "CMakeCache.txt").exists():
    run("cmake", "-S", str(nghttp2), "-B", str(ng_build), *cmake_platform, *ng_options)
run("cmake", "--build", str(ng_build), "--config", "Release",
    "--target", "nghttp2_static", "--parallel", "8")
ng_include = ng_build / "lib/includes"
(ng_include / "nghttp2").mkdir(parents=True, exist_ok=True)
shutil.copyfile(nghttp2 / "lib/includes/nghttp2/nghttp2.h",
                ng_include / "nghttp2/nghttp2.h")
ng_archive = (ng_build / "lib/Release/nghttp2.lib" if WINDOWS
              else ng_build / "lib/libnghttp2.a")

openssl_prefix = VENDOR / "openssl-install"
if not WINDOWS:
    openssl = source("openssl")
    if not (openssl_prefix / "lib64/libssl.a").exists():
        run("./Configure", OPENSSL_TARGET[HOST], "no-shared", "no-tests",
            "no-module", f"--prefix={openssl_prefix}",
            "--openssldir=/etc/ssl", "--libdir=lib64", cwd=openssl)
        run("make", "-j8", "build_sw", cwd=openssl)
        run("make", "install_sw", cwd=openssl)

zlib_build = VENDOR / "zlib-build"
zlib_prefix = VENDOR / "zlib-install"
zlib_options = ["-DZLIB_BUILD_SHARED=OFF", "-DZLIB_BUILD_STATIC=ON",
                "-DZLIB_BUILD_TESTING=OFF",
                f"-DCMAKE_INSTALL_PREFIX={zlib_prefix}"]
if WINDOWS:
    zlib_options += ["-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                     "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW"]
else:
    zlib_options += ["-DCMAKE_BUILD_TYPE=Release"]
run("cmake", "-S", str(zlib), "-B", str(zlib_build), *cmake_platform, *zlib_options)
run("cmake", "--build", str(zlib_build), "--config", "Release",
    "--target", "zlibstatic", "--parallel", "8")
run("cmake", "--install", str(zlib_build), "--config", "Release")
zlib_archive = zlib_prefix / "lib" / ("zs.lib" if WINDOWS
                                      else "libz.a")

curl_build = VENDOR / "curl-build"
curl_options = [
    "-DBUILD_CURL_EXE=OFF", "-DBUILD_SHARED_LIBS=OFF",
    "-DBUILD_STATIC_LIBS=ON", "-DBUILD_TESTING=OFF", "-DHTTP_ONLY=ON",
    "-DUSE_NGHTTP2=ON", "-DNGHTTP2_USE_STATIC_LIBS=ON",
    f"-DNGHTTP2_INCLUDE_DIR={ng_include}",
    f"-DNGHTTP2_LIBRARY={ng_archive}",
    "-DCURL_ZLIB=ON", "-DCURL_ZSTD=OFF", "-DCURL_BROTLI=OFF",
    f"-DZLIB_LIBRARY={zlib_archive}",
    f"-DZLIB_INCLUDE_DIR={zlib_prefix / 'include'}",
    "-DCURL_USE_LIBPSL=OFF", "-DCURL_USE_LIBSSH2=OFF",
]
if WINDOWS:
    curl_options += ["-DCURL_USE_SCHANNEL=ON", "-DCURL_USE_OPENSSL=OFF",
                     "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
                     "-DCMAKE_POLICY_DEFAULT_CMP0091=NEW"]
else:
    curl_options += [
        "-DCURL_USE_OPENSSL=ON", "-DCMAKE_BUILD_TYPE=Release",
        "-DOPENSSL_USE_STATIC_LIBS=TRUE",
        f"-DOPENSSL_INCLUDE_DIR={openssl_prefix / 'include'}",
        f"-DOPENSSL_SSL_LIBRARY={openssl_prefix / 'lib64/libssl.a'}",
        f"-DOPENSSL_CRYPTO_LIBRARY={openssl_prefix / 'lib64/libcrypto.a'}",
    ]
    if HOST == "macos-arm64":
        curl_options += ["-DUSE_APPLE_SECTRUST=ON", "-DUSE_LIBIDN2=OFF"]
run("cmake", "-S", str(curl), "-B", str(curl_build), *cmake_platform, *curl_options)
run("cmake", "--build", str(curl_build), "--config", "Release",
    "--target", "libcurl_static", "--parallel", "8")
curl_archive = (curl_build / "lib/Release/libcurl.lib" if WINDOWS
                else curl_build / "lib/libcurl.a")

for archive in (uv_build / ("Release/libuv.lib" if WINDOWS
                             else "libuv.a"), ng_archive, curl_archive,
                zlib_archive):
    shutil.copyfile(archive, ASSETS / archive.name)
if not WINDOWS:
    for name in ("libssl.a", "libcrypto.a"):
        shutil.copyfile(openssl_prefix / "lib64" / name, ASSETS / name)
    shutil.copyfile(openssl / "LICENSE.txt", NATIVE / "OPENSSL-LICENSE")

shutil.copytree(uv / "include", NATIVE / "include", dirs_exist_ok=True)
for name in ("unix.h", "win.h"):
    header = NATIVE / "include/uv" / name
    content = header.read_text()
    for sibling in ("threadpool.h", "tree.h", "linux.h", "os390.h",
                    "posix.h", "aix.h", "sunos.h", "darwin.h", "bsd.h"):
        content = content.replace(f'"uv/{sibling}"', f'"{sibling}"')
    header.write_text(content)
for header in (curl / "include/curl").glob("*.h"):
    shutil.copyfile(header, NATIVE / "include/curl" / header.name)
for filename, original in (("LIBUV-LICENSE", uv / "LICENSE"),
                           ("LIBCURL-LICENSE", curl / "COPYING"),
                           ("NGHTTP2-LICENSE", nghttp2 / "COPYING"),
                           ("ZLIB-LICENSE", zlib / "LICENSE")):
    shutil.copyfile(original, NATIVE / filename)

for asset in sorted(ASSETS.iterdir()):
    print(f"{HOST}: {sha256(asset.read_bytes()).hexdigest()} {asset.name}")
