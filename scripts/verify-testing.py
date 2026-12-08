"""Check stdlib test discovery, public boundaries, and failure reports."""

import argparse
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]


def run(zeo: Path, *args: str, success: bool) -> str:
    result = subprocess.run(
        [str(zeo), *args], cwd=ROOT, capture_output=True, text=True,
        encoding="utf-8", errors="replace", check=False,
    )
    if (result.returncode == 0) != success:
        raise AssertionError(f"unexpected exit {result.returncode}: {args}\n{result.stdout}{result.stderr}")
    return result.stdout + result.stderr


def contains(output: str, *parts: str) -> None:
    for part in parts:
        if part not in output:
            raise AssertionError(f"missing {part!r} in:\n{output}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zeo", required=True, type=Path)
    args = parser.parse_args()
    zeo = args.zeo.resolve()

    core = ROOT / "packages/core/package.toml"
    std = ROOT / "packages/std/package.toml"
    http = ROOT / "packages/http/package.toml"
    conformance = ROOT / "tests/testing-conformance/package.toml"

    listing = run(zeo, "test", str(core), "--list", success=True)
    contains(listing, "decimal::decimal_test::decimal digit count stays private to its pair",
             "test_core::ASCII classification")
    if "test_decimal::" in listing:
        raise AssertionError("the migrated decimal tests were still listed as integration tests")

    inline_listing = run(zeo, "test", str(http), "--list", "--locked", success=True)
    contains(inline_listing, "client::client::GET method uses native code zero")

    focused = run(zeo, "test", str(core), "--filter", "decimal digit count",
                  success=True)
    contains(focused, "PASS decimal::decimal_test::decimal digit count stays private to its pair",
             "1 passed; 0 failed")
    hosted = run(zeo, "test", str(std), "--filter", "empty console write",
                 "--locked", success=True)
    contains(hosted, "PASS console::console_test::empty console write uses the private writer",
             "1 passed; 0 failed")
    client = run(zeo, "test", str(http), "--filter", "HTTP methods map",
                 "--locked", success=True)
    contains(client, "PASS client::client_test::HTTP methods map to native codes",
             "1 passed; 0 failed")

    private = run(zeo, "check", str(conformance), "--target", "test_private",
                  "--locked", success=False)
    contains(private, "decimal.digit_count", "not visible",
             "private function declared here", "decimal.zeo")
    failure = run(zeo, "test", str(conformance), "--target", "test_failure",
                  "--filter", "failed expectation", "--locked", success=False)
    contains(failure, "FAIL test_failure::failed expectation points to the call",
             "main.zeo:12:5", "try std.testing.expect(false);", "cleanup ran",
             "Zeo test error code: 1", "0 passed; 1 failed")
    comparison = run(zeo, "test", str(conformance), "--target", "test_failure",
                     "--filter", "typed equality", "--locked", success=False)
    contains(comparison, "FAIL test_failure::typed equality reports expected and actual",
             "expected: -42", "actual: 17", "try std.testing.expect_equal::<i32>",
             "Zeo test error code: 1", "0 passed; 1 failed")
    print("stdlib test layouts, private access, and failure output passed")


if __name__ == "__main__":
    main()
