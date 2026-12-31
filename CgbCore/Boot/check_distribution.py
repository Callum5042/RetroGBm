#!/usr/bin/env python3
"""Check exact firmware fingerprints in built files, including uncompressed APK/AAB/ZIP members.

The rolling sum is only a fast rejection test. A full MD5 match is required.
No legacy firmware file or network connection is used. This is an inventory
check for two *specific complete images*, not a licensing or similarity audit.
"""
import argparse
import hashlib
from pathlib import Path, PurePosixPath
from zipfile import ZipFile

# Historical image size, byte sum and documented file-identification MD5.
LEGACY = (
    ("DMG", 256, 25198, "32fbbd84168d3482956eb3c5051637f5"),
    ("CGB", 2304, 193514, "dbfce9db9deaa2567f6a84fde55f9680"),
)


def find_image(data, size, byte_sum, digest):
    """Return the first exact fingerprint offset, including at the end, or None."""
    if len(data) < size:
        return None
    view = memoryview(data)
    current = sum(view[:size])
    for i in range(len(data) - size + 1):
        if current == byte_sum and hashlib.md5(view[i:i+size], usedforsecurity=False).hexdigest() == digest:
            return i
        if i + size < len(data):
            current += data[i+size] - data[i]
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("artifacts", nargs="+", type=Path)
    parser.add_argument("--expect-cgb", type=Path, metavar="OWN_CGB_BIN",
                        help="also require this generated image in each raw binary or each packaged libretrogbm.so")
    args = parser.parse_args()
    expected = args.expect_cgb.read_bytes() if args.expect_cgb else None
    if expected is not None and len(expected) != 0x900:
        parser.error("--expect-cgb requires the 2304-byte address-indexed CGB image")

    failed = False
    for path in args.artifacts:
        members = 0
        native = 0

        def inspect(label, data, expect_here):
            nonlocal failed, members, native
            members += 1
            for name, size, byte_sum, digest in LEGACY:
                offset = find_image(data, size, byte_sum, digest)
                if offset is not None:
                    print(f"FAIL {label}: legacy {name} fingerprint at file offset 0x{offset:X}")
                    failed = True
            if expected is not None and expect_here:
                native += 1
                if expected in data:
                    print(f"Found authored CGB image: {label}")
                else:
                    print(f"FAIL {label}: authored CGB image missing")
                    failed = True

        # Check the members themselves, not just the compressed container.
        if path.suffix.lower() in (".apk", ".aab", ".zip"):
            with ZipFile(path) as archive:
                for member in archive.infolist():
                    if not member.is_dir():
                        inspect(f"{path}!{member.filename}", archive.read(member),
                                PurePosixPath(member.filename).name == "libretrogbm.so")
        else:
            inspect(str(path), path.read_bytes(), True)
        if expected is not None and not native:
            print(f"FAIL {path}: no libretrogbm.so found")
            failed = True
        print(f"Scanned {path}: {members} file(s)")
    if not failed:
        print("PASS: neither complete historical firmware image was found.")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
