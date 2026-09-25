"""Measure the standalone standard-library MVP against local preview archives."""

import argparse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import threading
import time
import tomllib
import uuid


ROOT = Path(__file__).resolve().parents[1]
HOST = {"Windows": "windows-x64", "Linux": "linux-x64"}[platform.system()]
DEFAULT_ZEO = ROOT.parent / "chalk/target/debug" / ("zeo.exe" if HOST == "windows-x64" else "zeo")
PACKAGES = ("core", "std", "http")
TARGETS = {
    "windows-x64": {"fresh_install": 2, "cold_build": 15,
                    "warm_check": 2, "edit_run": 15, "shipping_build": 12},
    "linux-x64": {"fresh_install": 6, "cold_build": 22,
                  "warm_check": 4, "edit_run": 22, "shipping_build": 18},
}


def command(*args: str, cwd: Path | None = None, env: dict[str, str] | None = None) -> float:
    started = time.perf_counter()
    subprocess.run(args, cwd=cwd, env=env, check=True)
    return round(time.perf_counter() - started, 3)


def fixture_command(project: Path, zeo: Path, measure_file: Path, *args: str) -> float:
    environment = dict(os.environ)
    environment["ZSTD_MEASURE_FILE"] = str(measure_file)
    uv = shutil.which("uv") or str(Path.home() / ".local/bin/uv")
    command(uv, "run", "--no-project", "--with", "h2==4.3.0", "python",
            str(ROOT / "tests/http-fixture/serve.py"), str(zeo), *args,
            cwd=project, env=environment)
    result = json.loads(measure_file.read_text())
    if result["exit_code"] != 0:
        raise SystemExit(f"MVP app exited {result['exit_code']}")
    return result["seconds"]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", type=Path, default=DEFAULT_ZEO)
    args = parser.parse_args()
    zeo = args.zeo.resolve()
    versions = {
        name: tomllib.loads((ROOT / "packages" / name / "package.toml").read_text())["package"]["version"]
        for name in PACKAGES
    }
    registry = ROOT / "build/mvp-gate/registry"
    for name in PACKAGES:
        source = ROOT / "build/releases" / f"zeo-{name}-{versions[name]}.tar.gz"
        if not source.is_file():
            raise SystemExit(f"Build preview archives first: {source}")
        destination = registry / "zeo" / f"zeo-{name}" / f"{versions[name]}.tar.gz"
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)

    class Handler(SimpleHTTPRequestHandler):
        def __init__(self, *handler_args, **kwargs):
            super().__init__(*handler_args, directory=str(registry), **kwargs)

        def log_message(self, fmt: str, *log_args: object) -> None:
            pass

    project = ROOT / "build/mvp-gate" / HOST / uuid.uuid4().hex[:8]
    project.parent.mkdir(parents=True, exist_ok=True)
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        worker = threading.Thread(target=server.serve_forever)
        worker.start()
        try:
            fresh_started = time.perf_counter()
            command(str(zeo), "init", str(project))
            manifest = project / "package.toml"
            manifest.write_text(
                'manifest-version = 1\n\n[package]\nname = "mvp-gate"\n'
                'version = "0.1.0"\nsource-root = "src"\n\n[dependencies]\n'
                + "".join(
                    f'{name} = {{ registry = "zeo", package = "zeo-{name}", '
                    f'version = "{versions[name]}" }}\n'
                    for name in PACKAGES
                )
                + '\n[targets.app]\nkind = "executable"\nroot-module = "app"\n'
                '[targets.test_smoke]\nkind = "executable"\n'
                'root-module = "tests.smoke"\nintegration-test = true\n'
            )
            source = ROOT / "tests/mvp-acceptance/src"
            shutil.copytree(source / "app", project / "src/app", dirs_exist_ok=True)
            shutil.copytree(source / "tests", project / "src/tests", dirs_exist_ok=True)
            command(str(zeo), "fetch", str(manifest), "--registry-url",
                    f"http://127.0.0.1:{server.server_address[1]}")
            fresh = round(time.perf_counter() - fresh_started, 3)
        finally:
            server.shutdown()
            worker.join()

    manifest = project / "package.toml"
    command(str(zeo), "check", str(manifest), "--locked", cwd=project)
    command(str(zeo), "test", str(manifest), "--profile", "iteration", "--locked", cwd=project)
    cold = command(str(zeo), "build", "--profile", "iteration", "--locked", cwd=project)
    warm = command(str(zeo), "check", str(manifest), "--locked", cwd=project)
    measure_file = project / "run-measure.json"
    fixture_command(project, zeo, measure_file, "run", str(manifest),
                    "--target", "app", "--profile", "iteration", "--locked")
    app = project / "src/app/main.zeo"
    before = app.read_text()
    after = before.replace("MVP checks passed", "MVP checks passed after edit", 1)
    if before == after:
        raise SystemExit("Edit marker absent from copied app")
    app.write_text(after)
    edited = fixture_command(project, zeo, measure_file, "run", str(manifest),
                             "--target", "app", "--profile", "iteration", "--locked")
    shipping = command(str(zeo), "build", "--profile", "shipping", "--locked", cwd=project)
    fixture_command(project, zeo, measure_file, "run", str(manifest),
                    "--target", "app", "--profile", "shipping", "--locked")
    report = {
        "host": HOST, "compiler": str(zeo), "project": str(project),
        "versions": versions,
        "seconds": {"fresh_install": fresh, "cold_build": cold,
                    "warm_check": warm, "edit_run": edited,
                    "shipping_build": shipping},
    }
    report["targets_seconds"] = TARGETS[HOST]
    report["passed_targets"] = {
        name: elapsed <= TARGETS[HOST][name]
        for name, elapsed in report["seconds"].items()
    }
    report_file = ROOT / "build/mvp-gate" / f"{HOST}-latest.json"
    report_file.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    if not all(report["passed_targets"].values()):
        raise SystemExit("MVP developer-loop target exceeded")


if __name__ == "__main__":
    main()
