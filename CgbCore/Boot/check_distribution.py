#!/usr/bin/env python3
"""Reject complete legacy boot images in release binaries or unpacked APK/AAB members."""
from hashlib import md5
from pathlib import Path
import sys
from zipfile import ZipFile

# Both legacy images begin with LD SP,$FFFE. Confirm each candidate by its full digest.
PREFIX = bytes.fromhex("31 FE FF")
FINGERPRINTS = {256: "32fbbd84168d3482956eb3c5051637f5", 2304: "dbfce9db9deaa2567f6a84fde55f9680"}


def check(label, data):
    start = data.find(PREFIX)
    while start != -1:
        for size, fingerprint in FINGERPRINTS.items():
            if md5(data[start:start + size], usedforsecurity=False).hexdigest() == fingerprint:
                raise SystemExit(f"Legacy boot firmware in {label} at {start:#x}")
        start = data.find(PREFIX, start + 1)


def scan(path):
    if path.suffix.lower() in {".apk", ".aab", ".zip"}:
        with ZipFile(path) as archive:
            for name in archive.namelist():
                check(f"{path}:{name}", archive.read(name))
    else:
        check(path, path.read_bytes())


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: check_distribution.py <binary, archive or build directory>")
    path = Path(sys.argv[1])
    files = ([p for p in path.rglob("*") if p.name == "RetroGBm.exe" or p.suffix in {".apk", ".aab"}]
             if path.is_dir() else [path])
    if not files:
        raise SystemExit(f"No distribution artifacts in {path}")
    for file in files:
        scan(file)
        print(f"Checked {file}")
