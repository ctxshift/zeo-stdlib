"""Check the HTTP package's published native asset bytes."""

from hashlib import sha256
from pathlib import Path


package = Path(__file__).resolve().parents[2]
for line in (package / "src/native/assets.sha256").read_text().splitlines():
    expected, relative = line.split(maxsplit=1)
    asset = (package / relative).resolve()
    if not asset.is_relative_to(package):
        raise SystemExit(f"Asset leaves package: {relative}")
    actual = sha256(asset.read_bytes()).hexdigest()
    if actual != expected:
        raise SystemExit(f"Asset hash mismatch: {relative}")
print("HTTP native asset hashes: PASS")
