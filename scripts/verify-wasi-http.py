"""Exercise the locked WASI HTTPS client from an independent Zeo package."""

import argparse
import pathlib
import subprocess


PROJECT = pathlib.Path(__file__).resolve().parents[1] / "tests" / "wasi-http-consumer"


def run(zeo: str, *args: str, success: bool = True) -> str:
    result = subprocess.run(
        [zeo, *args], cwd=PROJECT, text=True, encoding="utf-8",
        capture_output=True, check=False,
    )
    if (result.returncode == 0) != success:
        raise AssertionError(
            f"zeo {' '.join(args)} exited {result.returncode}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result.stdout + result.stderr


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    parser.add_argument("--profile", choices=("iteration", "shipping"), default="iteration")
    parser.add_argument("--version", choices=("0.3.0", "0.3.1"), default="0.3.0")
    args = parser.parse_args()
    zeo = args.zeo
    global PROJECT
    if args.version == "0.3.1":
        PROJECT = PROJECT.with_name("wasi-http-consumer-031")

    run(zeo, "check", "package.toml", "--target", "app", "--locked")
    run(zeo, "build", "package.toml", "--target", "app", "--profile",
        args.profile, "--locked")
    inspected = run(zeo, "component", "inspect", "package.toml", "--target", "app")
    assert f"wasi:http/client@{args.version}" in inspected, inspected
    denied = run(zeo, "run", "build/app.wasm", success=False)
    assert "wasi:http/client" in denied or "http" in denied, denied
    run(zeo, "run", "build/app.wasm", "--allow-net", "all")
    print("WASI HTTPS upload/download, cancellation, and grant gate passed")


if __name__ == "__main__":
    main()
