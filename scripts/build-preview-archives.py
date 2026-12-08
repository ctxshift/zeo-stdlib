"""Build deterministic first-party source archives for the 0.x preview."""

from hashlib import sha256
from io import BytesIO
from pathlib import Path
import gzip
import subprocess
import tarfile
import tomllib


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "build/releases"
PACKAGES = ("core", "std", "http")


def git(*args: str) -> str:
    return subprocess.check_output(
        ["git", "-c", "core.autocrlf=true", "-C", str(ROOT), *args],
        text=True,
    ).strip()


def source_files(package: Path) -> list[Path]:
    prefix = package.relative_to(ROOT).as_posix()
    names = git("ls-files", "--", prefix + "/src/", prefix + "/wit/").splitlines()
    files = [ROOT / name for name in names]
    if not files or any(not file.is_file() for file in files):
        raise SystemExit(f"Missing tracked source in {package}")
    return sorted(files, key=lambda file: file.relative_to(package).as_posix())


def manifest_bytes(name: str, versions: dict[str, str]) -> bytes:
    manifest = (ROOT / "packages" / name / "package.toml").read_text()
    for dependency in ("core", "std"):
        original = f'{dependency} = {{ path = "../{dependency}" }}'
        if original in manifest:
            replacement = (f'{dependency} = {{ registry = "zeo", '
                           f'package = "zeo-{dependency}", '
                           f'version = "{versions[dependency]}" }}')
            manifest = manifest.replace(original, replacement)
    parsed = tomllib.loads(manifest)
    if parsed["package"]["name"] != f"zeo-{name}":
        raise SystemExit(f"Unexpected package name: {name}")
    if not parsed["package"].get("minimum-compiler-version"):
        raise SystemExit(f"Missing compiler compatibility floor: {name}")
    if parsed.get("dependencies") and any(
        "path" in dependency for dependency in parsed["dependencies"].values()
    ):
        raise SystemExit(f"Published package still has a path dependency: {name}")
    return manifest.encode("utf-8")


def append(archive: tarfile.TarFile, name: str, content: bytes) -> None:
    info = tarfile.TarInfo(name)
    info.size = len(content)
    info.mode = 0o644
    info.mtime = 0
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    archive.addfile(info, BytesIO(content))


def main() -> None:
    if git("status", "--porcelain"):
        raise SystemExit("Commit package changes before building preview archives")
    manifests = {
        name: tomllib.loads((ROOT / "packages" / name / "package.toml").read_text())
        for name in PACKAGES
    }
    versions = {name: manifest["package"]["version"]
                for name, manifest in manifests.items()}
    OUTPUT.mkdir(parents=True, exist_ok=True)
    hashes = []
    for name in PACKAGES:
        package = ROOT / "packages" / name
        filename = f"zeo-{name}-{versions[name]}.tar.gz"
        destination = OUTPUT / filename
        with destination.open("wb") as target:
            with gzip.GzipFile(fileobj=target, mode="wb", filename="", mtime=0) as compressed:
                with tarfile.open(fileobj=compressed, mode="w", format=tarfile.USTAR_FORMAT) as archive:
                    append(archive, "package.toml", manifest_bytes(name, versions))
                    for source in source_files(package):
                        relative = source.relative_to(package).as_posix()
                        append(archive, relative, source.read_bytes())
        digest = sha256(destination.read_bytes()).hexdigest()
        hashes.append(f"{digest}  {filename}")
        print(f"{destination}: {digest}")
    (OUTPUT / "SHA256SUMS").write_text("\n".join(hashes) + "\n")


if __name__ == "__main__":
    main()
