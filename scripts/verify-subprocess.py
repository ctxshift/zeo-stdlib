"""Exercise native subprocess orchestration through a locked Zeo consumer."""

import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "tests/subprocess-consumer/package.toml"


def verbatim(path: Path) -> str:
    return "\\\\?\\" + str(path)


def extended_lookup_cases(executable: Path, marker: Path) -> list[tuple[str, str, str]]:
    import ctypes

    child = marker.parent
    extended = verbatim(child)
    marker_suffix = r"\child\marker.exe"
    cases = [
        (r".\marker.exe", marker_suffix, extended),
        (r"..\child/marker.exe", marker_suffix, extended),
        ("marker", marker_suffix, extended),
        (f"{marker.drive}marker.exe", marker_suffix, extended),
        (str(marker)[len(marker.drive):], marker_suffix, extended),
        (verbatim(marker), marker_suffix, extended),
        ("path-only", r"\child\path; with space\path-only.exe", extended),
        (r".\parent-only.exe", "", extended),
        (r".\.", "", extended),
        (r".\..", "", extended),
        (r".\marker.exe", marker_suffix, "child."),
        (r".\marker.exe", marker_suffix, "child "),
    ]
    components = ["long-directory-" + str(index) + "-" + "a" * 26 for index in range(4)]
    long_image = child.joinpath(*components, "marker.exe")
    long_path = Path(verbatim(long_image))
    long_path.parent.mkdir(parents=True)
    shutil.copyfile(executable, long_path)
    (long_path.parent / "lookup-cwd.txt").touch()
    assert len(str(long_image)) > 260
    suffix = "\\child\\" + "\\".join([*components, "marker.exe"])
    relative = ".\\" + "\\".join([*components, "marker.exe"])
    cases += [
        (relative, suffix, extended),
        (relative, suffix, "child"),
        (str(long_image), suffix, extended),
        (verbatim(long_image), suffix, extended),
    ]
    short_dir = ctypes.create_unicode_buffer(260)
    length = ctypes.windll.kernel32.GetShortPathNameW(str(long_path.parent), short_dir, len(short_dir))
    if 0 < length < len(short_dir) - 1:
        long_cwd = str(long_path.parent)
        cases += [
            (r".\marker.exe", suffix, long_cwd),
            (f"{marker.drive}marker.exe", suffix, long_cwd),
            (str(long_image)[len(marker.drive):], suffix, long_cwd),
        ]
    return cases


def literal_cwd_cases(executable: Path, root: Path, cleanup: ExitStack) -> list[tuple[str, ...]]:
    cases = []
    for name, nested in (
        ("literal-dot.", False),
        ("literal-space ", False),
        ("ancestor-dot.", True),
        ("ancestor-space ", True),
    ):
        literal = Path(verbatim(root / name))
        literal.mkdir()
        cleanup.callback(shutil.rmtree, literal)
        decoy = root / name.rstrip(". ")
        if nested:
            literal /= "child"
            decoy /= "child"
            literal.mkdir()
        decoy.mkdir(parents=True)
        shutil.copyfile(executable, literal / "marker.exe")
        (literal / "lookup-cwd.txt").touch()
        (decoy / "marker.exe").write_bytes(b"not an executable")
        image = str(literal / "marker.exe")
        cases.append((image, r"\marker.exe", "child"))
        for program in (r".\marker.exe", image):
            cases.append((program, r"\marker.exe", str(literal), "unsupported-cwd"))
        if not nested:
            cases.append((r".\marker.exe", r"\marker.exe", str(literal) + "\\", "unsupported-cwd"))
    return cases


def verify_windows_lookup(executable: Path) -> None:
    with (
        tempfile.TemporaryDirectory(prefix="lookup-", dir=executable.parent) as temporary,
        ExitStack() as cleanup,
    ):
        root = Path(temporary)
        for relative in (
            "child/controlled.exe",
            "child/marker.exe",
            "marker.exe",
            "child/twin.com",
            "child/twin.exe",
            "child/tool name.exe",
            "child/a.multi.bin",
            "child/.exe",
            "child/..exe",
            "child/path; with space/path-only.exe",
            "child/path; with space/controlled.exe",
            "child/alternate/path-only.exe",
            "parent-only.exe",
        ):
            copy = root / relative
            copy.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(executable, copy)
        (root / "child" / "lookup-cwd.txt").touch()
        env = {**os.environ, "PATH": '"path; with space"'}
        env.pop("NODEFAULTCURRENTDIRECTORYINEXEPATH", None)
        marker = (root / "child" / "marker.exe").resolve()
        matrix = [
            (str(marker), r"\child\marker.exe"),
            ("twin", r"\child\twin.com"),
            ("twin.exe", r"\child\twin.exe"),
            ("tool name", r"\child\tool name.exe"),
            ("a.multi.bin", r"\child\a.multi.bin"),
        ]
        if len(marker.drive) == 2 and marker.drive.endswith(":"):
            matrix += [
                (f"{marker.drive}marker.exe", r"\child\marker.exe"),
                (str(marker)[len(marker.drive):], r"\child\marker.exe"),
            ]
        modes = ("lookup-plain", "lookup-edit", "lookup-group")
        cases = [(mode,) for mode in (*modes, "lookup-path")]
        cases.extend((mode, path, suffix) for mode in modes for path, suffix in matrix)
        if len(marker.drive) == 2 and marker.drive.endswith(":"):
            extended = extended_lookup_cases(executable, marker)
            cases.extend((mode, *case) for mode in modes for case in extended)
            literals = literal_cwd_cases(executable, root, cleanup)
            cases.extend((mode, *case) for mode in modes for case in literals)
        failures = []
        for arguments in cases:
            result = subprocess.run([executable, *arguments], cwd=root, env=env, capture_output=True, timeout=15)
            if result.returncode != 0:
                failures.append(f"{arguments!r} returned {result.returncode}: {result.stderr!r}")
        if failures:
            raise RuntimeError("\n".join(failures))
    print("Windows subprocess executable lookup checks passed")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zeo", required=True, type=Path)
    zeo = parser.parse_args().zeo.resolve(strict=True)
    build = MANIFEST.parent / "build" / "subprocess probe"
    build.mkdir(parents=True, exist_ok=True)
    executable = build / ("orchestrate.exe" if os.name == "nt" else "orchestrate")
    subprocess.run(
        [zeo, "build", MANIFEST, "--target", "host", "--profile", "iteration", "--locked", "-o", executable],
        cwd=ROOT, check=True, timeout=300,
    )
    env = {**os.environ, "ZSTD_ORCH_KEEP": "parent Ω",
           "ZSTD_ORCH_REMOVE": "synthetic secret", "ZSTD_ORCH_REPLACE": "old"}
    env.pop("ZSTD_ORCH_ADD", None)
    result = subprocess.run([executable, "exercise"], env=env, capture_output=True, timeout=40)
    if result.returncode != 0:
        raise RuntimeError(f"orchestration consumer returned {result.returncode}: {result.stderr!r}")
    if os.name == "nt":
        verify_windows_lookup(executable)
    else:
        import pty

        master, slave = pty.openpty()
        try:
            subprocess.run([executable, "orch-tty"], stdout=slave, stderr=subprocess.PIPE,
                           check=True, timeout=10)
        finally:
            os.close(slave)
            os.close(master)
    print("Native subprocess environment, pipes, groups and console checks passed")


if __name__ == "__main__":
    main()
