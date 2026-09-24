"""Fetch and run the staged preview from local or published archives."""

import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import platform
import shutil
import subprocess
import threading
import uuid


ROOT = Path(__file__).resolve().parents[1]
RELEASES = ROOT / "build/releases"
HOST = {"Windows": "windows-x64", "Linux": "linux-x64"}[platform.system()]
ZEO = ROOT.parent / "chalk/target/debug" / ("zeo.exe" if HOST == "windows-x64" else "zeo")


def run(*args: str) -> None:
    subprocess.run(args, cwd=ROOT, check=True)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--published", action="store_true",
                        help="fetch from GitHub Releases instead of a local registry")
    parser.add_argument("--github-repo", default="ctxshift/zeo-stdlib",
                        help="OWNER/REPO containing the private preview releases")
    parser.add_argument("--zeo", type=Path, default=ZEO,
                        help="Zeo compiler to use for the smoke run")
    args = parser.parse_args()
    zeo = args.zeo.resolve()
    registry = ROOT / "build/smoke-preview/registry"
    if not args.published:
        for name in ("zeo-core", "zeo-std", "zeo-http"):
            source = RELEASES / f"{name}-0.1.0.tar.gz"
            if not source.is_file():
                raise SystemExit(f"Build preview archives first: {source}")
            target = registry / "zeo" / name / "0.1.0.tar.gz"
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)

    class Handler(SimpleHTTPRequestHandler):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, directory=str(registry), **kwargs)

        def log_message(self, format: str, *args: object) -> None:
            pass

    project = ROOT / "build/smoke-preview" / HOST / uuid.uuid4().hex[:8]
    console_project = ROOT / "build/smoke-preview" / HOST / f"{uuid.uuid4().hex[:8]}-console"
    run(str(zeo), "init", str(console_project))
    app = project / "src/app"
    tests = project / "src/tests/http"
    native = project / "src/native"
    app.mkdir(parents=True)
    tests.mkdir(parents=True)
    native.mkdir(parents=True)
    (project / "package.toml").write_text(
        'manifest-version = 1\n'
        'native-sources = ["src/native/fixture.c"]\n'
        '[package]\nname = "http-preview-smoke"\nversion = "0.1.0"\n'
        'source-root = "src"\n'
        '[dependencies]\n'
        'http = { registry = "zeo", package = "zeo-http", version = "0.1.0" }\n'
        '[targets.app]\nkind = "executable"\nroot-module = "app"\n'
        '[targets.verify_http]\nkind = "executable"\n'
        'root-module = "tests.http"\nintegration-test = true\n'
    )
    shutil.copyfile(ROOT / "tests/http-client-consumer/src/app/main.zeo",
                    app / "main.zeo")
    (tests / "main.zeo").write_text(
        'use http.client as client;\n'
        'test "published HTTP client rejects an invalid URL" {\n'
        '    const owner = client.open();\n'
        '    match client.get(move owner, "http://", 1000) {\n'
        '        Result.Err(_) => {}\n'
        '        Result.Ok(response) => { _ = client.close(move response); test.expect(false); }\n'
        '    }\n'
        '}\n'
    )
    shutil.copyfile(ROOT / "tests/http-client-consumer/src/native/fixture.c",
                    native / "fixture.c")

    if args.published:
        run(str(zeo), "fetch", str(console_project / "package.toml"),
            "--github-repo", args.github_repo)
        run(str(zeo), "fetch", str(project / "package.toml"),
            "--github-repo", args.github_repo)
    else:
        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
            worker = threading.Thread(target=server.serve_forever)
            worker.start()
            try:
                base = f"http://127.0.0.1:{server.server_address[1]}"
                run(str(zeo), "fetch", str(console_project / "package.toml"),
                    "--registry-url", base)
                run(str(zeo), "fetch", str(project / "package.toml"),
                    "--registry-url", base)
            finally:
                server.shutdown()
                worker.join()

    for profile in ("iteration", "shipping"):
        run(str(zeo), "run", str(console_project / "package.toml"),
            "--target", "app", "--profile", profile, "--locked")
        run("uv", "run", "--with", "h2==4.3.0", "python",
            str(ROOT / "tests/http-fixture/serve.py"), str(zeo), "run",
            str(project / "package.toml"), "--target", "app",
            "--profile", profile, "--locked")
    run(str(zeo), "test", str(console_project / "package.toml"),
        "--profile", "iteration", "--locked")
    run("uv", "run", "--with", "h2==4.3.0", "python",
        str(ROOT / "tests/http-fixture/serve.py"), str(zeo), "test",
        str(project / "package.toml"), "--target", "verify_http",
        "--profile", "iteration", "--locked")
    print(f"Preview fetch and run passed: {project}")


if __name__ == "__main__":
    main()
