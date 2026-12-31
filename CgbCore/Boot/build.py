#!/usr/bin/env python3
"""Regenerate RetroGBm's two original boot images from startup.asm (RGBDS 1.0.0)."""
import argparse
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
HEADER = HERE.parent / "Include" / "RetroGBm" / "Bootrom.h"


def assemble(directory, colour):
    """Return address-indexed bytes; the CGB's header window is not ROM."""
    name, size = ("cgb", 0x900) if colour else ("dmg", 0x100)
    obj, rom = directory / (name + ".o"), directory / (name + ".bin")
    defines = ["-D", "CGB=1"] if colour else []
    subprocess.run(["rgbasm", "-Wall", "-Werror", *defines, "-o", obj, HERE / "startup.asm"],
                   check=True)
    subprocess.run(["rgblink", "-x", "-p", "0", "-o", rom, obj], check=True)
    data = rom.read_bytes()
    if not 0x100 <= len(data) <= size or data[0xFE:0x100] != bytes([0xE0, 0x50]):
        raise ValueError(f"{name}: invalid image dimensions or missing FF50 hand-off")
    if colour and (len(data) <= 0x200 or any(data[0x100:0x200])):
        raise ValueError("cgb: missing high bank or code in the cartridge header window")
    return data.ljust(size, b"\0")


def declaration(name, data):
    # Preserve absolute ROM addresses without printing pages of unused fill.
    lines = [f"inline constexpr auto {name} = [] {{",
             f"    std::array<std::uint8_t, 0x{len(data):04X}> image{{}};"]
    for start, end in [(0, 0xFE), (0xFE, 0x100), (0x200, len(data))]:
        used = data[start:end].rstrip(b"\0")
        if not used:
            continue
        lines.append(f"    detail::Place(image, 0x{start:04X}, {{")
        for i in range(0, len(used), 16):
            lines.append("        " + ", ".join(f"0x{b:02X}" for b in used[i:i + 16]) + ",")
        lines.append("    });")
    lines.extend(["    return image;", "}();"])
    return "\n".join(lines)


def header(dmg, cgb):
    preamble = """// Generated from CgbCore/Boot/startup.asm by CgbCore/Boot/build.py. Do not edit.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace RetroGBmBoot
{
namespace detail
{
template<std::size_t N, std::size_t M>
constexpr void Place(std::array<std::uint8_t, N>& image, std::size_t address,
                     const std::uint8_t (&bytes)[M])
{
    for (std::size_t i = 0; i < M; ++i) image[address + i] = bytes[i];
}
}
"""
    return (preamble + "\n" + declaration("Dmg", dmg) + "\n\n" +
            declaration("Cgb", cgb) + "\n}\n").encode("ascii")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify the committed header; do not rewrite it")
    parser.add_argument("--bin-dir", type=Path, help="also export the address-indexed .bin files here")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory() as tmp:
            dmg, cgb = [assemble(Path(tmp), colour) for colour in (False, True)]
    except FileNotFoundError as exc:
        parser.exit(2, f"Missing build tool: {exc.filename}. Add RGBDS 1.0.0 to PATH.\n")

    expected = header(dmg, cgb)
    if args.check:
        if not HEADER.is_file() or HEADER.read_text(encoding="ascii").splitlines() != expected.decode("ascii").splitlines():
            parser.exit(1, "Bootrom.h is stale; run build.py to regenerate it.\n")
        print("Bootrom.h matches startup.asm.")
    else:
        HEADER.write_bytes(expected)
        print("Generated Bootrom.h.")

    if args.bin_dir:
        args.bin_dir.mkdir(parents=True, exist_ok=True)
        for name, data in [("dmg", dmg), ("cgb", cgb)]:
            (args.bin_dir / ("retrogbm-" + name + ".bin")).write_bytes(data)


if __name__ == "__main__":
    main()
