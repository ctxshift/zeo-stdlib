"""Helpers for validating, packaging, smoke-testing, and publishing stdlib previews."""

from __future__ import annotations

import argparse
from hashlib import sha256
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import threading
import tomllib
import zipfile


ROOT = Path(__file__).resolve().parents[1]
ALL_PACKAGES = ("core", "std", "http")
PACKAGE_SETS = {
    "all": ("core", "std", "http"),
    "core": ("core",),
    "std": ("std",),
    "http": ("http",),
    "core-and-std": ("core", "std"),
    "std-and-http": ("std", "http"),
}
VERSION_RE = re.compile(r"^v[0-9]+\.[0-9]+\.[0-9]+([.-][0-9A-Za-z.-]+)?$")
SHA_LINE_RE = re.compile(r"^([0-9a-fA-F]{64})\s+\*?(.+)$")

REQUIRED_ARCHIVE_FILES = {
    "core": (
        "package.toml",
        "src/binary/binary.zeo",
        "src/bits/bits.zeo",
        "src/ring/ring.zeo",
        "src/testing/testing.zeo",
        "src/native/float.c",
    ),
    "std": (
        "package.toml",
        "src/native/assets/linux-arm64/libuv.a",
        "src/native/assets/windows-arm64/libuv.lib",
        "src/native/unix.c",
        "src/native/wasi/unix.c",
        "src/unix/unix.zeo",
        "src/testing/testing.zeo",
    ),
    "http": (
        "package.toml",
        "src/client/client.zeo",
        "src/native/client.c",
        "src/native/assets/linux-arm64/libcurl.a",
        "src/native/assets/macos-arm64/libcurl.a",
        "src/native/assets/windows-arm64/libcurl.lib",
    ),
}

RELEASE_TITLES = {
    "core": "Zeo core",
    "std": "Zeo std",
    "http": "Zeo HTTP",
}


def run_checked(cmd: list[str], *, cwd: Path = ROOT, input_text: str | None = None) -> str:
    result = subprocess.run(
        cmd,
        cwd=cwd,
        input=input_text,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if result.returncode != 0:
        raise SystemExit(
            f"Command failed ({result.returncode}): {' '.join(cmd)}\n"
            f"--- stdout ---\n{result.stdout}"
            f"--- stderr ---\n{result.stderr}"
        )
    return result.stdout


def load_manifest_versions() -> dict[str, str]:
    versions: dict[str, str] = {}
    for name in ALL_PACKAGES:
        manifest = ROOT / "packages" / name / "package.toml"
        parsed = tomllib.loads(manifest.read_text(encoding="utf-8"))
        versions[name] = str(parsed["package"]["version"])
    return versions


def parse_packages_csv(csv_value: str) -> tuple[str, ...]:
    requested = tuple(part.strip() for part in csv_value.split(",") if part.strip())
    if not requested or any(name not in ALL_PACKAGES for name in requested):
        raise SystemExit(f"Invalid packages list: {csv_value!r}")
    ordered = tuple(name for name in ALL_PACKAGES if name in requested)
    return ordered


def verify_sha256_manifest(manifest_path: Path, base_dir: Path, expected_files: tuple[str, ...] | None = None) -> None:
    if not manifest_path.is_file():
        raise SystemExit(f"Missing checksum manifest: {manifest_path}")
    seen: dict[str, str] = {}
    for raw_line in manifest_path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line:
            continue
        match = SHA_LINE_RE.match(line)
        if not match:
            raise SystemExit(f"Malformed checksum line in {manifest_path}: {raw_line!r}")
        digest, rel_name = match.group(1).lower(), match.group(2).strip()
        if expected_files is not None and rel_name not in expected_files:
            continue
        target = base_dir / rel_name
        if not target.is_file():
            raise SystemExit(f"Missing checksummed file: {target}")
        actual = sha256(target.read_bytes()).hexdigest().lower()
        if actual != digest:
            raise SystemExit(f"Checksum mismatch for {target}: expected {digest}, got {actual}")
        seen[rel_name] = digest
    if expected_files is not None:
        missing = [name for name in expected_files if name not in seen]
        if missing:
            raise SystemExit(f"Checksum manifest {manifest_path} missing entries: {missing}")


def verify_lockfiles(versions: dict[str, str]) -> int:
    tracked = run_checked(["git", "-C", str(ROOT), "ls-files", "*package.lock"]).splitlines()
    expected_by_pkg = {f"zeo-{name}": version for name, version in versions.items()}
    for rel in tracked:
        lock_path = ROOT / rel
        parsed = tomllib.loads(lock_path.read_text(encoding="utf-8"))
        for entry in parsed.get("packages", []):
            pkg_name = entry.get("name")
            if pkg_name in expected_by_pkg and entry.get("version") != expected_by_pkg[pkg_name]:
                raise SystemExit(
                    f"Lockfile {rel} pins {pkg_name} {entry.get('version')!r}, "
                    f"expected {expected_by_pkg[pkg_name]!r}"
                )
    return len(tracked)


def validate_member_path(member_name: str) -> PurePosixPath:
    if not member_name or "\\" in member_name or member_name.startswith("/"):
        raise SystemExit(f"Unsafe archive member path: {member_name!r}")
    path = PurePosixPath(member_name)
    if not path.parts or any(part in ("", ".", "..") for part in path.parts):
        raise SystemExit(f"Invalid archive member path segments: {member_name!r}")
    return path


def write_github_output(path: Path | None, values: dict[str, str]) -> None:
    if path is None:
        return
    with path.open("a", encoding="utf-8", newline="\n") as handle:
        for key, value in values.items():
            handle.write(f"{key}={value}\n")


def cmd_plan(args: argparse.Namespace) -> None:
    if not VERSION_RE.match(args.zeo_version):
        raise SystemExit(f"Invalid zeo_version format: {args.zeo_version!r}")
    selected = PACKAGE_SETS.get(args.packages)
    if selected is None:
        raise SystemExit(f"Unknown package selection: {args.packages!r}")

    versions = load_manifest_versions()
    lock_count = verify_lockfiles(versions)
    native_dir = ROOT / "packages/std/src/native"
    verify_sha256_manifest(native_dir / "assets.sha256", native_dir)
    http_dir = ROOT / "packages/http"
    verify_sha256_manifest(http_dir / "src/native/assets.sha256", http_dir)

    dry_run = args.dry_run.strip().lower() == "true"
    tags = {name: f"zeo-{name}-v{versions[name]}" for name in selected}
    if not dry_run:
        for name in selected:
            tag = tags[name]
            check = subprocess.run(
                ["gh", "release", "view", tag, "--repo", args.repo, "--json", "tagName"],
                cwd=ROOT,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if check.returncode == 0:
                raise SystemExit(f"Release {tag} already exists in {args.repo}; bump version before releasing")
            stderr_lower = check.stderr.lower()
            if "release not found" not in stderr_lower and "http 404" not in stderr_lower:
                raise SystemExit(
                    f"Unable to check existing release {tag} in {args.repo}:\n{check.stderr}"
                )

    outputs = {
        "packages_csv": ",".join(selected),
        "core_version": versions["core"],
        "std_version": versions["std"],
        "http_version": versions["http"],
        "include_http": "true" if "http" in selected else "false",
    }
    write_github_output(args.github_output, outputs)
    print(json.dumps({"dry_run": dry_run, "lockfiles": lock_count, "tags": tags, **outputs}, indent=2))


def cmd_install_zeo(args: argparse.Namespace) -> None:
    dest = Path(args.dest).resolve()
    dest.mkdir(parents=True, exist_ok=True)
    archive_name = f"zeo-{args.version}-{args.target}.{args.archive_ext}"
    run_checked(
        [
            "gh", "release", "download", args.version,
            "--repo", args.compiler_repo,
            "--pattern", archive_name,
            "--pattern", "SHA256SUMS",
            "--dir", str(dest),
            "--clobber",
        ]
    )
    verify_sha256_manifest(dest / "SHA256SUMS", dest, (archive_name,))
    archive_path = dest / archive_name

    if args.archive_ext == "zip":
        with zipfile.ZipFile(archive_path, "r") as zf:
            for info in zf.infolist():
                if info.is_dir():
                    continue
                rel = validate_member_path(info.filename)
                out = dest.joinpath(*rel.parts)
                out.parent.mkdir(parents=True, exist_ok=True)
                with zf.open(info, "r") as src, out.open("wb") as dst:
                    shutil.copyfileobj(src, dst)
        zeo_bin = dest / "bin/zeo.exe"
    elif args.archive_ext == "tar.gz":
        with tarfile.open(archive_path, "r:gz") as tf:
            for member in tf.getmembers():
                if member.isdir():
                    continue
                if not member.isfile():
                    raise SystemExit(f"Unsupported non-regular tar entry: {member.name!r}")
                rel = validate_member_path(member.name)
                out = dest.joinpath(*rel.parts)
                out.parent.mkdir(parents=True, exist_ok=True)
                src = tf.extractfile(member)
                if src is None:
                    raise SystemExit(f"Missing payload for tar entry: {member.name!r}")
                with src, out.open("wb") as dst:
                    shutil.copyfileobj(src, dst)
                out.chmod(0o755 if rel.parts[0] == "bin" else 0o644)
        zeo_bin = dest / "bin/zeo"
    else:
        raise SystemExit(f"Unsupported archive extension: {args.archive_ext!r}")

    if not zeo_bin.is_file():
        raise SystemExit(f"Extracted compiler binary missing: {zeo_bin}")
    if os.name != "nt":
        zeo_bin.chmod(zeo_bin.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    version_out = run_checked([str(zeo_bin), "--version"], cwd=dest).strip()
    print(f"Installed {version_out} at {zeo_bin}")
    write_github_output(args.github_output, {"zeo_bin": str(zeo_bin)})


def cmd_verify_archives(args: argparse.Namespace) -> None:
    archives_dir = Path(args.archives_dir).resolve()
    versions = load_manifest_versions()
    expected = tuple(f"zeo-{name}-{versions[name]}.tar.gz" for name in ALL_PACKAGES)
    verify_sha256_manifest(archives_dir / "SHA256SUMS", archives_dir, expected)

    for name in ALL_PACKAGES:
        archive = archives_dir / f"zeo-{name}-{versions[name]}.tar.gz"
        with tarfile.open(archive, "r:gz") as tf:
            members = set(tf.getnames())
            for member in tf.getmembers():
                validate_member_path(member.name)
        for required in REQUIRED_ARCHIVE_FILES[name]:
            if required not in members:
                raise SystemExit(f"Archive {archive.name} missing required entry: {required}")
        print(f"Verified archive {archive.name} ({len(members)} entries)")


def run_smoke_project(
    *,
    zeo: Path,
    selected: tuple[str, ...],
    versions: dict[str, str],
    include_http: bool,
    fetch_args: list[str],
    std_file_smoke: bool = False,
) -> None:
    tmp_dir = Path(tempfile.mkdtemp(prefix="zeo-release-smoke-"))
    try:
        (tmp_dir / "src/app").mkdir(parents=True)
        cache_args = ["--package-cache", str(tmp_dir / "package-cache")]
        pure_core = selected == ("core",)
        use_http = include_http and not pure_core
        deps: list[str] = []
        expected_locks: list[str] = []

        if pure_core:
            deps.append(
                f'core = {{ registry = "zeo", package = "zeo-core", version = "{versions["core"]}" }}'
            )
            expected_locks.append(versions["core"])
            source = "\n".join([
                "use core.bits as bits;",
                "fn main() -> i32 {",
                "    if bits.is_power_of_two_u32(64) {",
                "        return 0;",
                "    }",
                "    return 1;",
                "}",
                "",
            ])
        else:
            deps.append(
                f'std = {{ registry = "zeo", package = "zeo-std", version = "{versions["std"]}" }}'
            )
            expected_locks.extend([versions["core"], versions["std"]])
            lines = ["use std;"]
            if use_http:
                deps.append(
                    f'http = {{ registry = "zeo", package = "zeo-http", version = "{versions["http"]}" }}'
                )
                expected_locks.append(versions["http"])
                lines.append("use http.client as client;")
            lines.append("fn main() -> i32 {")
            if use_http:
                lines.extend([
                    "    const owner = client.open();",
                    '    match client.get(move owner, "http://", 1000) {',
                    "        Result.Err(_) => {}",
                    "        Result.Ok(response) => { _ = client.close(move response); return 1; }",
                    "    }",
                ])
            if std_file_smoke:
                lines.extend([
                    '    match std.file.metadata("package.toml") {',
                    "        Result.Ok(metadata) => {",
                    "            if metadata.kind == std.file.EntryKind.File && metadata.size > 0 { return 0; }",
                    "        }",
                    "        Result.Err(_) => {}",
                    "    }",
                    "    return 1;",
                ])
            else:
                lines.extend([
                    '    _ = std.console.println("release smoke ok");',
                    "    return 0;",
                ])
            lines.extend(["}", ""])
            source = "\n".join(lines)

        manifest_path = tmp_dir / "package.toml"
        manifest_path.write_text(
            "\n".join([
                "manifest-version = 1",
                "[package]",
                'name = "release-smoke"',
                'version = "0.1.0"',
                'source-root = "src"',
                "[dependencies]",
                *deps,
                "[targets.app]",
                'kind = "executable"',
                'root-module = "app"',
                "",
            ]),
            encoding="utf-8",
        )
        (tmp_dir / "src/app/main.zeo").write_text(source, encoding="utf-8")

        run_checked([str(zeo), "fetch", str(manifest_path), *cache_args, *fetch_args], cwd=tmp_dir)
        lock_parsed = tomllib.loads((tmp_dir / "package.lock").read_text(encoding="utf-8"))
        locked_versions = {entry["name"]: entry["version"] for entry in lock_parsed.get("packages", [])}
        if locked_versions.get("zeo-core") != versions["core"]:
            raise SystemExit(f"Unexpected locked zeo-core version: {locked_versions}")
        if not pure_core and locked_versions.get("zeo-std") != versions["std"]:
            raise SystemExit(f"Unexpected locked zeo-std version: {locked_versions}")
        if use_http and locked_versions.get("zeo-http") != versions["http"]:
            raise SystemExit(f"Unexpected locked zeo-http version: {locked_versions}")

        run_checked([str(zeo), "check", str(manifest_path), "--locked", *cache_args], cwd=tmp_dir)
        exe_name = "app-shipping.exe" if os.name == "nt" else "app-shipping"
        exe_path = tmp_dir / "build" / exe_name
        run_checked(
            [
                str(zeo), "build", str(manifest_path),
                "--target", "app", "--profile", "shipping", "--locked",
                "-o", str(exe_path), *cache_args,
            ],
            cwd=tmp_dir,
        )
        output = run_checked([str(exe_path)], cwd=tmp_dir).strip()
        if not pure_core and not std_file_smoke and output != "release smoke ok":
            raise SystemExit(f"Unexpected smoke executable stdout: {output!r}")
        print(f"Smoke passed ({','.join(selected)}; http={use_http}; versions={expected_locks})")
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


def cmd_smoke_local(args: argparse.Namespace) -> None:
    archives_dir = Path(args.archives_dir).resolve()
    versions = load_manifest_versions()
    selected = parse_packages_csv(args.packages)
    verify_sha256_manifest(
        archives_dir / "SHA256SUMS",
        archives_dir,
        tuple(f"zeo-{name}-{versions[name]}.tar.gz" for name in ALL_PACKAGES),
    )

    with tempfile.TemporaryDirectory(prefix="zeo-local-registry-") as tmp:
        registry = Path(tmp)
        for name in ALL_PACKAGES:
            ver = versions[name]
            src = archives_dir / f"zeo-{name}-{ver}.tar.gz"
            dst = registry / "zeo" / f"zeo-{name}" / f"{ver}.tar.gz"
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, dst)

        class QuietHandler(SimpleHTTPRequestHandler):
            def __init__(self, *h_args, **h_kwargs):
                super().__init__(*h_args, directory=str(registry), **h_kwargs)

            def log_message(self, format: str, *h_args: object) -> None:
                pass

        with ThreadingHTTPServer(("127.0.0.1", 0), QuietHandler) as server:
            worker = threading.Thread(target=server.serve_forever, daemon=True)
            worker.start()
            try:
                url = f"http://127.0.0.1:{server.server_address[1]}"
                run_smoke_project(
                    zeo=Path(args.zeo).resolve(),
                    selected=selected,
                    versions=versions,
                    include_http=args.include_http,
                    fetch_args=["--registry-url", url],
                    std_file_smoke=args.std_file_smoke,
                )
            finally:
                server.shutdown()
                worker.join()


def cmd_smoke_published(args: argparse.Namespace) -> None:
    versions = load_manifest_versions()
    selected = parse_packages_csv(args.packages)
    run_smoke_project(
        zeo=Path(args.zeo).resolve(),
        selected=selected,
        versions=versions,
        include_http="http" in selected,
        fetch_args=["--github-repo", args.repo],
    )


def cmd_publish(args: argparse.Namespace) -> None:
    archives_dir = Path(args.archives_dir).resolve()
    versions = load_manifest_versions()
    selected = parse_packages_csv(args.packages)
    prerelease = args.prerelease.strip().lower() == "true"

    expected = tuple(f"zeo-{name}-{versions[name]}.tar.gz" for name in ALL_PACKAGES)
    verify_sha256_manifest(archives_dir / "SHA256SUMS", archives_dir, expected)

    for name in selected:
        ver = versions[name]
        tag = f"zeo-{name}-v{ver}"
        title = f"{RELEASE_TITLES[name]} {ver}" + (" preview" if prerelease else "")
        asset = archives_dir / f"zeo-{name}-{ver}.tar.gz"
        notes_file = ROOT / "docs/releases" / f"{tag}.md"

        cmd = [
            "gh", "release", "create", tag,
            str(asset),
            "--repo", args.repo,
            "--target", args.target_sha,
            "--title", title,
        ]
        if prerelease:
            cmd.append("--prerelease")
        if notes_file.is_file():
            cmd.extend(["--notes-file", str(notes_file)])
        else:
            cmd.append("--generate-notes")

        url = run_checked(cmd).strip()
        print(f"Published {tag}: {url}")


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    plan = sub.add_parser("plan")
    plan.add_argument("--packages", required=True)
    plan.add_argument("--zeo-version", required=True)
    plan.add_argument("--dry-run", required=True)
    plan.add_argument("--repo", required=True)
    plan.add_argument("--github-output", type=Path)

    install = sub.add_parser("install-zeo")
    install.add_argument("--version", required=True)
    install.add_argument("--target", required=True)
    install.add_argument("--archive-ext", required=True, choices=("zip", "tar.gz"))
    install.add_argument("--dest", required=True)
    install.add_argument("--compiler-repo", default="ctxshift/zeo")
    install.add_argument("--github-output", type=Path)

    verify_arch = sub.add_parser("verify-archives")
    verify_arch.add_argument("--archives-dir", required=True)

    smoke_loc = sub.add_parser("smoke-local")
    smoke_loc.add_argument("--zeo", required=True)
    smoke_loc.add_argument("--archives-dir", required=True)
    smoke_loc.add_argument("--packages", required=True)
    smoke_loc.add_argument("--include-http", action="store_true")
    smoke_loc.add_argument("--std-file-smoke", action="store_true",
                           help="exercise Std file metadata on targets without strict floating-point support")

    smoke_pub = sub.add_parser("smoke-published")
    smoke_pub.add_argument("--zeo", required=True)
    smoke_pub.add_argument("--repo", required=True)
    smoke_pub.add_argument("--packages", required=True)

    pub = sub.add_parser("publish")
    pub.add_argument("--archives-dir", required=True)
    pub.add_argument("--packages", required=True)
    pub.add_argument("--repo", required=True)
    pub.add_argument("--target-sha", required=True)
    pub.add_argument("--prerelease", required=True)

    return parser


def main() -> int:
    args = build_parser().parse_args()
    handlers = {
        "plan": cmd_plan,
        "install-zeo": cmd_install_zeo,
        "verify-archives": cmd_verify_archives,
        "smoke-local": cmd_smoke_local,
        "smoke-published": cmd_smoke_published,
        "publish": cmd_publish,
    }
    handlers[args.command](args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
