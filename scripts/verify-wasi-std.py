"""Exercise the locked WASI std consumer and its host-grant diagnostics."""

import argparse
import pathlib
import subprocess


PROJECT = pathlib.Path(__file__).resolve().parents[1] / "tests" / "wasi-std-consumer"


def run(zeo: str, *args: str, success: bool = True) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        [zeo, *args], cwd=PROJECT, text=True, encoding="utf-8",
        capture_output=True, check=False,
    )
    if (result.returncode == 0) != success:
        raise AssertionError(
            f"zeo {' '.join(args)} exited {result.returncode}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--zeo", default="zeo")
    zeo = parser.parse_args().zeo

    run(zeo, "check", "package.toml", "--target", "app", "--locked")
    app = run(zeo, "run", "package.toml", "--target", "app", "--locked")
    assert "Zeo WASI std ✓" in app.stdout, app.stdout

    for name in ("hosted std basics", "process inputs", "monotonic and wall clocks"):
        output = run(
            zeo, "test", "package.toml", "--target", "app", "--locked",
            "--filter", name, "--profile", "iteration",
        )
        assert "1 passed; 0 failed" in output.stdout, output.stdout

    denied = run(
        zeo, "test", "package.toml", "--target", "app", "--locked",
        "--filter", "environment grant", "--profile", "iteration", success=False,
    )
    assert "FAIL app::main::environment grant" in denied.stdout, denied.stdout
    assert "main.zeo:" in denied.stdout, denied.stdout
    assert "Option.None" in denied.stdout, denied.stdout

    granted = run(
        zeo, "test", "package.toml", "--target", "app", "--locked",
        "--filter", "environment grant", "--allow-env", "ZEO_WASI_FLAG=ok",
        "--profile", "iteration",
    )
    assert "1 passed; 0 failed" in granted.stdout, granted.stdout
    run(zeo, "build", "package.toml", "--target", "app", "--locked", "--profile", "shipping")
    print("WASI std consumer, guest tests, grant diagnostics, and shipping build passed")


if __name__ == "__main__":
    main()
