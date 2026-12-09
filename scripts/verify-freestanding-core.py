"""Build and run the Core contract on both freestanding direct-Wasm targets."""

import argparse
import io
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
FIXTURE = Path("tests/freestanding-core-consumer/package.toml")
ARTIFACTS = Path("target/freestanding-core")

RUN_MODULE = """
const assert = require("node:assert/strict");
const fs = require("node:fs");
const modulePath = process.argv[1];
const wasmModule = new WebAssembly.Module(fs.readFileSync(modulePath));
const imports = WebAssembly.Module.imports(wasmModule);
assert.strictEqual(imports.length, 0, JSON.stringify(imports));
const result = new WebAssembly.Instance(wasmModule).exports.verify_core();
assert.strictEqual(result, 0, "verify_core returned " + result);
"""


def run(*args: str | Path, success: bool = True) -> str:
    result = subprocess.run(
        args, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        encoding="utf-8", errors="replace", check=False,
    )
    if (result.returncode == 0) != success:
        raise RuntimeError(
            f"unexpected exit {result.returncode}: {subprocess.list2cmdline(args)}\n"
            f"{result.stdout}"
        )
    return result.stdout


def read_exact(stream: io.BytesIO, length: int) -> bytes:
    data = stream.read(length)
    if len(data) != length:
        raise RuntimeError("truncated Wasm data")
    return data


def read_u32(stream: io.BytesIO) -> int:
    value = 0
    for shift in range(0, 32, 7):
        byte = read_exact(stream, 1)[0]
        if shift == 28 and byte > 0x0F:
            raise RuntimeError("invalid Wasm section length or name length")
        value |= (byte & 0x7F) << shift
        if byte < 0x80:
            return value
    raise RuntimeError("invalid Wasm unsigned LEB128 integer")


def verify_object(path: Path, explanation: str) -> None:
    stream = io.BytesIO((ROOT / path).read_bytes())
    if stream.read(8) != b"\x00asm\x01\x00\x00\x00":
        raise RuntimeError(f"{path} lacks the Wasm v1 header")
    while section_id := stream.read(1):
        payload = read_exact(stream, read_u32(stream))
        if section_id == b"\x00":
            custom = io.BytesIO(payload)
            if read_exact(custom, read_u32(custom)) == b"linking":
                break
    else:
        raise RuntimeError(f"{path} lacks a linking custom section")

    # Zeo reports C generation, native object work, and linking as separate records.
    records = explanation.splitlines()
    if not any(line.startswith("check: ") for line in records):
        raise RuntimeError(f"{path} lacks build explanation output:\n{explanation}")
    if any(line.startswith(("C ", "object ", "link: ")) for line in records):
        raise RuntimeError(f"{path} used native compilation or linking:\n{explanation}")


def verify_float_object_rejection(zeo: Path) -> None:
    scratch = Path(tempfile.mkdtemp(prefix="freestanding-decimal-", dir=ROOT / "target"))
    try:
        manifest = scratch / "package.toml"
        manifest.write_text(
            """manifest-version = 1

[package]
name = "freestanding-decimal-probe"
version = "0.1.0"
source-root = "src"

[dependencies]
core = { path = "../../packages/core" }

[targets.wasm64]
kind = "shared-library"
platform = "wasm64-freestanding"
root-module = "app"
""",
            encoding="utf-8",
        )
        source = scratch / "src/app/main.zeo"
        source.parent.mkdir(parents=True)
        source.write_text(
            """use core.decimal;

export C fn verify_decimal() -> i32 {
    match decimal.parse_f64("1.25") {
        Result.Ok(value) => { if value == 1.25 { return 0; } }
        Result.Err(error) => {}
    }
    return 1;
}
""",
            encoding="utf-8",
        )
        output = scratch / "decimal.o"
        run(zeo, "lock", manifest)
        diagnostic = run(
            zeo, "build", manifest, "--target", "wasm64", "--backend", "direct-wasm",
            "--emit-object", "--locked", "-o", output, success=False,
        )
        if "--emit-object does not support native sources" not in diagnostic or output.exists():
            raise RuntimeError(f"unexpected decimal object build result:\n{diagnostic}")
        print("wasm64 floating-point parse object rejected because it requires native sources")
    finally:
        shutil.rmtree(scratch)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zeo", required=True, type=Path)
    zeo = parser.parse_args().zeo.resolve()
    (ROOT / ARTIFACTS).mkdir(parents=True, exist_ok=True)

    for bits in (64, 32):
        target = f"wasm{bits}"
        object_path = ARTIFACTS / f"app{bits}.o"
        module_path = ARTIFACTS / f"app{bits}.wasm"
        build = (zeo, "build", FIXTURE, "--target", target, "--backend", "direct-wasm")
        explain = run(*build, "--emit-object", "--locked", "--explain", "-o", object_path)
        verify_object(object_path, explain)
        print(f"{target} object has a Wasm linking section and no native build records")
        run(*build, "--locked", "-o", module_path)
        run("node", "-e", RUN_MODULE, module_path)
        print(f"{target} module has no host imports and verify_core returned 0")

    verify_float_object_rejection(zeo)
    print(run(zeo, "test", FIXTURE, "--target", "host_test", "--locked"), end="")


if __name__ == "__main__":
    main()
