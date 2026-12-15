"""Build mode5.gba, a small test ROM for GBA bitmap mode 5.

Run with Python 3 from any folder: python make_mode5.py
It needs no ARM toolchain: the few instructions are encoded below.

What the ROM shows (BG2 in mode 5, 160 x 128 pixels):
- Page 1 (no keys held): a gradient, red increasing to the right and
  green increasing downwards, inside a one pixel white border. The
  rest of the screen is the dark grey backdrop.
- Hold A: page 2 at VRAM 0xA000, an 8 x 8 checkerboard of blue and
  yellow inside a white border.
- Hold B: BG2 is scaled (PA = 0xAB, PD = 0xCD) so the 160 x 128 page
  fills the whole 240 x 160 screen. Hold A and B together for page 2
  scaled. (B rather than R, which not every frontend binds.)

The header has no Nintendo logo, so it boots in emulators that skip
the BIOS intro, not on hardware or with a real BIOS file.
"""

import os
import struct

ROM_BASE = 0x08000000
CODE = 0xC0
DATA = 0x400

AL, EQ, NE = 0xE, 0x0, 0x1


def immediate(value):
    """Encode a data processing immediate as rotate and 8-bit value."""
    for rotate in range(16):
        rotated = ((value << (2 * rotate)) | (value >> (32 - 2 * rotate))) & 0xFFFFFFFF
        if rotated < 0x100:
            return (rotate << 8) | rotated
    raise ValueError(f"0x{value:X} can't be an immediate")


def data_processing(cond, opcode, rd, rn, value, s=0):
    return (cond << 28) | (1 << 25) | (opcode << 21) | (s << 20) | (rn << 16) | (rd << 12) | immediate(value)


def mov(rd, value, cond=AL): return data_processing(cond, 0xD, rd, 0, value)
def orr(rd, rn, value, cond=AL): return data_processing(cond, 0xC, rd, rn, value)
def add(rd, rn, value): return data_processing(AL, 0x4, rd, rn, value)
def subs(rd, rn, value): return data_processing(AL, 0x2, rd, rn, value, s=1)
def tst(rn, value): return data_processing(AL, 0x8, 0, rn, value, s=1)


def strh(rd, rn, offset=0):
    return 0xE1C000B0 | (rn << 16) | (rd << 12) | ((offset >> 4) << 8) | (offset & 15)


def ldrh(rd, rn, offset=0):
    return 0xE1D000B0 | (rn << 16) | (rd << 12) | ((offset >> 4) << 8) | (offset & 15)


def ldr_post(rd, rn, step): return 0xE4900000 | (rn << 16) | (rd << 12) | step
def str_post(rd, rn, step): return 0xE4800000 | (rn << 16) | (rd << 12) | step


def branch(cond, at, target):
    return (cond << 28) | (0xA << 24) | (((target - (at + 8)) >> 2) & 0xFFFFFF)


def ldr_literal(rd, at, literal):
    return 0xE59F0000 | (rd << 12) | (literal - (at + 8))


def rgb(r, g, b):
    return r | (g << 5) | (b << 10)


def gradient_page():
    pixels = []
    for y in range(128):
        for x in range(160):
            if x in (0, 159) or y in (0, 127):
                pixels.append(rgb(31, 31, 31))
            else:
                pixels.append(rgb(x * 31 // 159, y * 31 // 127, 0))
    return pixels


def checkerboard_page():
    pixels = []
    for y in range(128):
        for x in range(160):
            if x in (0, 159) or y in (0, 127):
                pixels.append(rgb(31, 31, 31))
            elif ((x // 8) + (y // 8)) % 2:
                pixels.append(rgb(31, 31, 0))
            else:
                pixels.append(rgb(0, 0, 31))
    return pixels


def build():
    pages = gradient_page() + checkerboard_page()
    data = struct.pack(f"<{len(pages)}H", *pages)
    words = len(data) // 4

    # Two passes: the first finds where the literal pool lands.
    literals = [0x294A, ROM_BASE + DATA]
    pool = 0
    for _ in range(2):
        code = []
        at = lambda: CODE + 4 * len(code)
        literal = lambda n: pool + 4 * n
        code.append(mov(0, 0x04000000))                # r0 = I/O
        code.append(mov(1, 0x05000000))                # r1 = palette
        code.append(ldr_literal(2, at(), literal(0)))  # backdrop: dark grey
        code.append(strh(2, 1))
        code.append(mov(1, 0x06000000))                # r1 = VRAM
        code.append(ldr_literal(2, at(), literal(1)))  # r2 = both pages
        code.append(mov(3, words))
        copy = at()
        code.append(ldr_post(4, 2, 4))
        code.append(str_post(4, 1, 4))
        code.append(subs(3, 3, 1))
        code.append(branch(NE, at(), copy))
        code.append(add(6, 0, 0x130))                  # r6 = KEYINPUT
        main = at()
        code.append(ldrh(5, 6))                        # keys read 0 when held
        code.append(mov(7, 0x400))                     # BG2 on
        code.append(orr(7, 7, 5))                      # mode 5
        code.append(tst(5, 0x001))                     # A: page 2
        code.append(orr(7, 7, 0x10, EQ))
        code.append(strh(7, 0))                        # DISPCNT
        code.append(mov(8, 0x100))                     # PA and PD 1.0
        code.append(mov(9, 0x100))
        code.append(tst(5, 0x002))                     # B: fill the screen
        code.append(mov(8, 0xAB, EQ))
        code.append(mov(9, 0xCD, EQ))
        code.append(strh(8, 0, 0x20))                  # BG2PA
        code.append(strh(9, 0, 0x26))                  # BG2PD
        code.append(branch(AL, at(), main))
        pool = at()

    rom = bytearray(DATA + len(data))
    struct.pack_into("<I", rom, 0, branch(AL, 0, CODE))
    rom[0xA0:0xAC] = b"RGBM MODE5\0\0"
    rom[0xAC:0xB0] = b"RMD5"
    rom[0xB0:0xB2] = b"00"
    rom[0xB2] = 0x96
    rom[0xBD] = (-(sum(rom[0xA0:0xBD]) + 0x19)) & 0xFF
    for i, word in enumerate(code + literals):
        struct.pack_into("<I", rom, CODE + 4 * i, word)
    assert CODE + 4 * (len(code) + len(literals)) <= DATA
    rom[DATA:] = data
    return bytes(rom)


if __name__ == "__main__":
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mode5.gba")
    with open(path, "wb") as file:
        file.write(build())
    print(f"Wrote {path}")
