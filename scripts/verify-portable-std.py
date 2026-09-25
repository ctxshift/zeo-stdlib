"""Run the same std consumer source with the host and WASI backends."""

import argparse
import pathlib
import subprocess


PROJECT = pathlib.Path(__file__).resolve().parents[1] / "tests" / "portable-std-consumer"


def run(zeo: str, *args: str) -> str:
    result = subprocess.run(
        [zeo, *args], cwd=PROJECT, text=True, encoding="utf-8",
        capture_output=True, check=False,
    )
    if result.returncode != 0:
        raise AssertionError(
            f"zeo {' '.join(args)} exited {result.returncode}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result.stdout


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", required=True)
    zeo = str(pathlib.Path(parser.parse_args().zeo).resolve())

    run(zeo, "lock", "package.toml")
    for target in ("host", "component"):
        run(zeo, "check", "package.toml", "--target", target, "--locked")
        output = run(
            zeo, "run", "package.toml", "--target", target,
            "--profile", "iteration", "--locked",
        )
        assert output == "portable std ok\n", (target, output)
        output = run(
            zeo, "test", "package.toml", "--target", target,
            "--filter", "portable std surface", "--profile", "iteration", "--locked",
        )
        assert "1 passed; 0 failed" in output, (target, output)
    print("portable std source passed on host and WASI backends")


if __name__ == "__main__":
    main()
