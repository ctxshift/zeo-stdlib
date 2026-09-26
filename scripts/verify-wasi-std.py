"""Exercise the locked WASI std consumer and its host-grant diagnostics."""

import argparse
import pathlib
import subprocess
import tempfile


PROJECT = pathlib.Path(__file__).resolve().parents[1] / "tests" / "wasi-std-consumer"
ROOT = PROJECT.parents[1]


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

    for name in (
        "hosted std basics", "process inputs", "monotonic and wall clocks",
        "WASI one-shot timer completes", "WASI cancellation completes",
        "WASI structured timer scope",
        "WASI timer deadline and invalid wait",
        "file stream rejects unsupported duplex mode",
        "WASI DNS requires a network grant",
    ):
        output = run(
            zeo, "test", "package.toml", "--target", "app", "--locked",
            "--filter", name, "--profile", "iteration",
        )
        assert "1 passed; 0 failed" in output.stdout, output.stdout

    denied_file = run(
        zeo, "test", "package.toml", "--target", "app", "--locked",
        "--filter", "ungranted file path", "--profile", "iteration",
    )
    assert "1 passed; 0 failed" in denied_file.stdout, denied_file.stdout
    with tempfile.TemporaryDirectory(prefix="zeo-wasi-preopen-") as temporary:
        (pathlib.Path(temporary) / "fixture.txt").write_bytes(b"abcde")
        for name in ("preopened file supports exact read", "preopened file supports write",
                     "preopened directory supports metadata",
                     "preopened file streams report data", "file stream terminal error"):
            opened = run(
                zeo, "test", "package.toml", "--target", "app", "--locked",
                "--filter", name, "--allow-dir", f"{temporary}::/input",
                "--profile", "iteration",
            )
            assert "1 passed; 0 failed" in opened.stdout, opened.stdout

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
    dns = run(
        zeo, "test", "package.toml", "--target", "app", "--locked",
        "--filter", "WASI DNS resolves", "--allow-net", "all",
        "--profile", "iteration",
    )
    assert "1 passed; 0 failed" in dns.stdout, dns.stdout
    tcp = run(
        zeo, "test", "package.toml", "--target", "test_tcp", "--locked",
        "--allow-net", "all", "--profile", "iteration",
    )
    assert "4 passed; 0 failed" in tcp.stdout, tcp.stdout
    denied_tcp = run(
        zeo, "test", "package.toml", "--target", "test_tcp", "--locked",
        "--filter", "TCP listener binds an ephemeral port", "--profile", "iteration",
        success=False,
    )
    assert "FAIL test_tcp::TCP listener binds an ephemeral port" in denied_tcp.stdout
    udp = run(
        zeo, "test", "package.toml", "--target", "test_udp", "--locked",
        "--allow-net", "all", "--profile", "iteration",
    )
    assert "5 passed; 0 failed" in udp.stdout, udp.stdout
    denied_udp = run(
        zeo, "test", "package.toml", "--target", "test_udp", "--locked",
        "--filter", "UDP sends a datagram", "--profile", "iteration",
        success=False,
    )
    assert "FAIL test_udp::UDP sends a datagram" in denied_udp.stdout
    run(zeo, "build", "package.toml", "--target", "app", "--locked", "--profile", "shipping")

    with tempfile.TemporaryDirectory(prefix="zeo-wasi-http-backend-") as temporary:
        directory = pathlib.Path(temporary)
        (directory / "src" / "app").mkdir(parents=True)
        (directory / "src" / "app" / "main.zeo").write_text(
            "fn main() -> i32 { return 0; }\n", encoding="utf-8"
        )
        http = (ROOT / "packages" / "http").as_posix()
        (directory / "package.toml").write_text(
            "manifest-version = 1\n[package]\nname = 'wasi-http-probe'\n"
            "version = '0.1.0'\nsource-root = 'src'\n"
            f"[dependencies]\nhttp = {{ path = '{http}' }}\n"
            "[targets.app]\nkind = 'component'\nroot-module = 'app'\n"
            "world = 'wasi:cli/command@0.3.0'\n",
            encoding="utf-8",
        )
        lock = subprocess.run(
            [zeo, "lock", "package.toml"], cwd=directory,
            text=True, encoding="utf-8", capture_output=True, check=False,
        )
        assert lock.returncode == 0, lock.stderr
        unsupported = subprocess.run(
            [zeo, "build", "package.toml", "--target", "app", "--locked"],
            cwd=directory, text=True, encoding="utf-8", capture_output=True,
            check=False,
        )
        assert unsupported.returncode != 0, unsupported.stdout
        assert "zeo-http" in unsupported.stderr, unsupported.stderr
        assert "no wasi-sources backend" in unsupported.stderr, unsupported.stderr
    print("WASI std consumer, guest tests, grants, shipping build, and HTTP backend gate passed")


if __name__ == "__main__":
    main()
