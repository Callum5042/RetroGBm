#!/usr/bin/env python3
"""Reject unexpected ABI loss and any unaligned ELF load segment in a Play bundle."""
import struct
import sys
import zipfile

REQUIRED = {"arm64-v8a", "armeabi-v7a", "x86", "x86_64"}
PAGE16K_ABIS = {"arm64-v8a", "x86_64"}


def verify_elf(name, data, required_alignment):
    if data[:4] != b'\x7fELF' or data[5:6] != b'\x01':
        raise ValueError(f"{name}: expected a little-endian ELF file")
    if data[4] == 2:
        phoff, = struct.unpack_from("<Q", data, 32)
        entsize, count = struct.unpack_from("<HH", data, 54)
        row, offset, vaddr, align = "<IIQQQQQQ", 2, 3, 7
    elif data[4] == 1:
        phoff, = struct.unpack_from("<I", data, 28)
        entsize, count = struct.unpack_from("<HH", data, 42)
        row, offset, vaddr, align = "<IIIIIIII", 1, 2, 7
    else:
        raise ValueError(f"{name}: unknown ELF class")
    if entsize < struct.calcsize(row):
        raise ValueError(f"{name}: malformed program header")
    loads = 0
    for i in range(count):
        segment = struct.unpack_from(row, data, phoff + entsize * i)
        if segment[0] == 1:  # PT_LOAD
            loads += 1
            if segment[align] < required_alignment or (segment[offset] - segment[vaddr]) % required_alignment != 0:
                raise ValueError(f"{name}: PT_LOAD {i} has insufficient alignment (need {required_alignment} bytes)")
    if not loads:
        raise ValueError(f"{name}: no PT_LOAD segments")


def main(path):
    emulator_abis = set()
    so_count = 0
    with zipfile.ZipFile(path) as bundle:
        for name in bundle.namelist():
            parts = name.split("/")
            if len(parts) == 4 and parts[1] == "lib" and parts[3].endswith(".so"):
                # Android's 16 KiB page-size mode is 64-bit. The app itself
                # is linked at 16 KiB on every ABI; NDK-supplied 32-bit
                # dependencies may legitimately use 4 KiB pages.
                need_16k = parts[2] in PAGE16K_ABIS or parts[3] == "libretrogbm.so"
                verify_elf(name, bundle.read(name), 16384 if need_16k else 4096)
                so_count += 1
                if parts[0] == "base" and parts[3] == "libretrogbm.so":
                    emulator_abis.add(parts[2])
    if emulator_abis != REQUIRED:
        raise ValueError(f"libretrogbm.so ABIs: expected {sorted(REQUIRED)}, found {sorted(emulator_abis)}")
    print(f"{so_count} shared libraries checked; all four emulator ABIs present; ELF alignment OK")


if __name__ == "__main__":
    main(sys.argv[1])
