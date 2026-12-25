"""Build effects.gba, a test ROM for GBA windows and colour special effects.

Run with Python 3 from any folder: python make_effects.py
It needs no ARM toolchain: the ARM code is encoded below.

Like the mGBA suite's video tests, each case has two pictures:
- Actual (no keys held): the PPU draws the scene with the case's
  window and blending registers.
- Expected (hold A): this script works the same picture out from
  GBATEK's rules, and the ROM shows it as a mode 3 bitmap.
On an accurate emulator the two match. Right and Left step through
the cases, wrapping round. The ROM starts on case 1.

The scene, in mode 0, is the same in every case:
- BG0 (priority 0): red vertical stripes 16 pixels wide.
- BG1 (priority 1): blue horizontal stripes 16 pixels high.
- BG2 (priority 2): an orange checkerboard of 8 pixel squares, with
  the backdrop (dark grey) showing in the other squares.
- A white 32 x 32 sprite at (24, 20), priority 0.

The cases:
1. WIN0 rectangle: BG0 and OBJ inside, BG1 and BG2 outside.
2. WIN0 and WIN1 overlapping: WIN0 (BG0) wins over WIN1 (BG1, OBJ),
   BG2 outside.
3. Window edges: WIN0's left edge is right of its right edge, so it
   wraps round the screen; WIN1's right edge is past the screen.
   GBATEK says the first is read as ending at the screen edge; this
   case follows mGBA, which wraps, as hardware tests found.
4. OBJ window: a diamond-shaped sprite shows BG0 inside it and isn't
   drawn itself; BG1, BG2 and OBJ outside.
5. Alpha blending of BG0 over BG1, BG2 and the backdrop, with EVA 20
   (treated as 16) and EVB 6, so bright colours clip at 31.
6. Brightness increase of BG1 and BG2, EVY 6.
7. Brightness decrease of BG0, OBJ and the backdrop, EVY 11.
8. A semi-transparent magenta sprite, alpha blended with whatever is
   behind it although BLDCNT selects no effect.
9. Case 5's blending, turned off inside a WIN0 rectangle by WININ's
   effects bit.

The header has no Nintendo logo, so it boots in emulators that skip
the BIOS intro, not on hardware or with a real BIOS file.
"""

import os
import struct

ROM_BASE = 0x08000000
IO = 0x04000000
WIDTH, HEIGHT = 240, 160

# Registers, as offsets from 0x04000000.
DISPCNT, VCOUNT, KEYINPUT = 0x00, 0x06, 0x130
BG0CNT, BG1CNT, BG2CNT = 0x08, 0x0A, 0x0C
BG2PA, BG2PB, BG2PC, BG2PD = 0x20, 0x22, 0x24, 0x26
BG2X_L, BG2X_H, BG2Y_L, BG2Y_H = 0x28, 0x2A, 0x2C, 0x2E
WIN0H, WIN1H, WIN0V, WIN1V, WININ, WINOUT = 0x40, 0x42, 0x44, 0x46, 0x48, 0x4A
MOSAIC, BLDCNT, BLDALPHA, BLDY = 0x4C, 0x50, 0x52, 0x54

# DISPCNT bits.
BG0, BG1, BG2, OBJ, OBJ_1D = 0x100, 0x200, 0x400, 0x1000, 0x40
WIN0, WIN1, OBJWIN = 0x2000, 0x4000, 0x8000
SCENE = BG0 | BG1 | BG2 | OBJ | OBJ_1D

# Layer bits, as in WININ, WINOUT and BLDCNT's targets.
L_BG0, L_BG1, L_BG2, L_OBJ, L_BD, L_EFFECTS = 1, 2, 4, 16, 32, 32


def rgb(r, g, b):
    return r | (g << 5) | (b << 10)


BACKDROP = rgb(6, 6, 8)
RED = rgb(31, 6, 4)
BLUE = rgb(4, 10, 31)
ORANGE = rgb(31, 24, 10)
WHITE = rgb(30, 30, 30)
MAGENTA = rgb(28, 4, 26)

# --- The scene -------------------------------------------------------------

# BG tiles (4bpp, char base 0): 0 transparent, 1 red, 2 blue, 3 orange.
# Maps: BG0 at screen base 28 (0xE000), BG1 at 29, BG2 at 30.
BG_MAP_BASES = {0: 0xE000, 1: 0xE800, 2: 0xF000}
BG_CONTROL = {0: 0x1C00, 1: 0x1D01, 2: 0x1E02}  # priority 0, 1, 2


def bg_tile(background, x, y):
    """The tile (and colour index) of a background at a screen pixel."""
    if background == 0:
        return 1 if (x // 16) % 2 == 0 else 0
    if background == 1:
        return 2 if (y // 16) % 2 == 0 else 0
    return 3 if ((x // 8) + (y // 8)) % 2 == 0 else 0


class Sprite:
    def __init__(self, x, y, size, kind, bank=0):
        self.x, self.y, self.size, self.kind, self.bank = x, y, size, kind, bank

    def pixel(self, x, y):
        """The colour index at a screen pixel, 0 for transparent."""
        u, v = x - self.x, y - self.y
        if not (0 <= u < self.size and 0 <= v < self.size):
            return 0
        if self.kind == "window":
            return 1 if abs(u - 31.5) + abs(v - 31.5) < 30 else 0
        return 1

    def oam(self):
        mode = {"normal": 0, "semi": 1, "window": 2}[self.kind]
        size = {32: 2, 64: 3}[self.size]
        tile = 17 if self.kind == "window" else 1
        attribute0 = self.y | (mode << 10)
        attribute1 = self.x | (size << 14)
        attribute2 = tile | (self.bank << 12)  # priority 0
        return attribute0, attribute1, attribute2


WHITE_SQUARE = Sprite(24, 20, 32, "normal")


def obj_tiles():
    """OBJ tiles 0 (transparent), 1-16 (a solid 32 x 32 sprite) and 17-80
    (the 64 x 64 diamond), laid out for 1D mapping."""
    data = bytearray(81 * 32)
    for tile in range(1, 17):
        data[tile * 32:(tile + 1) * 32] = b"\x11" * 32
    diamond = Sprite(0, 0, 64, "window")
    for v in range(64):
        for u in range(64):
            if diamond.pixel(u, v):
                tile = 17 + (v // 8) * 8 + u // 8
                offset = tile * 32 + (v % 8) * 4 + (u % 8) // 2
                data[offset] |= 1 << ((u % 2) * 4)
    return bytes(data)


def bg_tiles():
    data = bytearray(4 * 32)
    for tile in range(1, 4):
        data[tile * 32:(tile + 1) * 32] = bytes([tile * 0x11]) * 32
    return bytes(data)


def bg_maps():
    data = bytearray(3 * 0x800)
    for background in range(3):
        for row in range(32):
            for column in range(32):
                tile = bg_tile(background, column * 8, row * 8)
                struct.pack_into("<H", data, background * 0x800 + (row * 32 + column) * 2, tile)
    return bytes(data)


def palettes():
    data = bytearray(1024)
    for index, colour in enumerate([BACKDROP, RED, BLUE, ORANGE]):
        struct.pack_into("<H", data, index * 2, colour)
    struct.pack_into("<H", data, 512 + 1 * 2, WHITE)
    struct.pack_into("<H", data, 512 + 17 * 2, MAGENTA)
    return bytes(data)


# --- The cases -------------------------------------------------------------

def window(left, right):
    return (left << 8) | right


ALPHA = {BLDCNT: L_BG0 | (1 << 6) | ((L_BG1 | L_BG2 | L_BD) << 8), BLDALPHA: 20 | (6 << 8)}

CASES = [
    ("WIN0 rectangle", SCENE | WIN0, [WHITE_SQUARE],
     {WIN0H: window(40, 200), WIN0V: window(30, 130), WININ: L_BG0 | L_OBJ, WINOUT: L_BG1 | L_BG2}),
    ("WIN0 over WIN1", SCENE | WIN0 | WIN1, [WHITE_SQUARE],
     {WIN0H: window(20, 140), WIN0V: window(20, 100), WIN1H: window(100, 220), WIN1V: window(60, 140),
      WININ: L_BG0 | ((L_BG1 | L_OBJ) << 8), WINOUT: L_BG2}),
    ("Window edges", SCENE | WIN0 | WIN1, [WHITE_SQUARE],
     {WIN0H: window(200, 40), WIN0V: window(30, 90), WIN1H: window(120, 250), WIN1V: window(100, 150),
      WININ: L_BG0 | (L_BG1 << 8), WINOUT: L_BG2 | L_OBJ}),
    ("OBJ window", SCENE | OBJWIN, [WHITE_SQUARE, Sprite(88, 48, 64, "window")],
     {WINOUT: (L_BG1 | L_BG2 | L_OBJ) | (L_BG0 << 8)}),
    ("Alpha blending", SCENE, [WHITE_SQUARE], dict(ALPHA)),
    ("Brightness increase", SCENE, [WHITE_SQUARE],
     {BLDCNT: L_BG1 | L_BG2 | (2 << 6), BLDY: 6}),
    ("Brightness decrease", SCENE, [WHITE_SQUARE],
     {BLDCNT: L_BG0 | L_OBJ | L_BD | (3 << 6), BLDY: 11}),
    ("Semi-transparent sprite", SCENE, [WHITE_SQUARE, Sprite(104, 64, 32, "semi", bank=1)],
     {BLDCNT: (L_BG0 | L_BG1 | L_BG2 | L_BD) << 8, BLDALPHA: 7 | (9 << 8)}),
    ("Effects off in a window", SCENE | WIN0, [WHITE_SQUARE],
     {**ALPHA, WIN0H: window(60, 180), WIN0V: window(40, 120),
      WININ: L_BG0 | L_BG1 | L_BG2 | L_OBJ, WINOUT: L_BG0 | L_BG1 | L_BG2 | L_OBJ | L_EFFECTS}),
]


def oam(sprites):
    data = bytearray(1024)
    for entry in range(128):
        struct.pack_into("<H", data, entry * 8, 0x0200)  # Hidden
    for entry, sprite in enumerate(sprites):
        struct.pack_into("<HHH", data, entry * 8, *sprite.oam())
    return bytes(data)


# --- The Expected pictures, from GBATEK's rules ----------------------------

def in_range(start, end, value, limit):
    """Inside a window edge pair. A right or bottom edge past the screen
    stops at the screen's edge, and a left or top edge after the right or
    bottom one wraps round (not as GBATEK says; see case 3)."""
    end = min(end, limit)
    if start <= end:
        return start <= value < end
    return value >= start or value < end


def channels(colour):
    return colour & 31, (colour >> 5) & 31, (colour >> 10) & 31


def blend(top, bottom, eva, evb):
    eva, evb = min(eva, 16), min(evb, 16)
    mixed = [min(31, (a * eva + b * evb) >> 4) for a, b in zip(channels(top), channels(bottom))]
    return rgb(*mixed)


def brighten(colour, evy):
    evy = min(evy, 16)
    return rgb(*[c + (((31 - c) * evy) >> 4) for c in channels(colour)])


def darken(colour, evy):
    evy = min(evy, 16)
    return rgb(*[c - ((c * evy) >> 4) for c in channels(colour)])


def render(control, sprites, registers):
    reg = lambda name: registers.get(name, 0)
    obj_palette = {0: WHITE, 1: MAGENTA}
    bg_colours = {1: RED, 2: BLUE, 3: ORANGE}
    windows = control & (WIN0 | WIN1 | OBJWIN)
    pixels = []
    for y in range(HEIGHT):
        for x in range(WIDTH):
            # Which window region the pixel is in, and what it allows.
            allowed = 0x3F
            if windows:
                def inside(h, v):
                    return (in_range(reg(h) >> 8, reg(h) & 0xFF, x, WIDTH)
                            and in_range(reg(v) >> 8, reg(v) & 0xFF, y, HEIGHT))
                in_obj_window = (control & OBJWIN) and (control & OBJ) and any(
                    s.kind == "window" and s.pixel(x, y) for s in sprites)
                if control & WIN0 and inside(WIN0H, WIN0V):
                    allowed = reg(WININ) & 0x3F
                elif control & WIN1 and inside(WIN1H, WIN1V):
                    allowed = (reg(WININ) >> 8) & 0x3F
                elif in_obj_window:
                    allowed = (reg(WINOUT) >> 8) & 0x3F
                else:
                    allowed = reg(WINOUT) & 0x3F

            # The layers at this pixel, front to back. A sprite is in front
            # of a background of the same priority. Sprites here are all
            # priority 0 and don't overlap.
            layers = []
            if control & OBJ and allowed & L_OBJ:
                for sprite in sprites:
                    if sprite.kind != "window" and sprite.pixel(x, y):
                        layers.append((0, 0, obj_palette[sprite.bank], L_OBJ, sprite.kind == "semi"))
                        break
            for background in range(3):
                tile = bg_tile(background, x, y)
                if control & (BG0 << background) and allowed & (1 << background) and tile:
                    layers.append((background, 1, bg_colours[tile], 1 << background, False))
            layers.sort(key=lambda layer: (layer[0], layer[1]))
            layers.append((4, 2, BACKDROP, L_BD, False))

            top, bottom = layers[0], layers[1] if len(layers) > 1 else None
            colour = top[2]
            effects = reg(BLDCNT)
            mode = (effects >> 6) & 3
            first = effects & 0x3F
            second = (effects >> 8) & 0x3F
            eva, evb, evy = reg(BLDALPHA) & 31, (reg(BLDALPHA) >> 8) & 31, reg(BLDY) & 31
            second_target = bottom is not None and bottom[3] & second
            # A semi-transparent sprite blends even with effects turned off.
            if top[4] and second_target:
                colour = blend(top[2], bottom[2], eva, evb)
            elif allowed & L_EFFECTS:
                if mode == 1 and top[3] & first and second_target:
                    colour = blend(top[2], bottom[2], eva, evb)
                elif mode == 2 and top[3] & first:
                    colour = brighten(top[2], evy)
                elif mode == 3 and top[3] & first:
                    colour = darken(top[2], evy)
            pixels.append(colour)
    return struct.pack(f"<{len(pixels)}H", *pixels)


# --- ARM code --------------------------------------------------------------

AL, EQ, NE = 0xE, 0x0, 0x1


class Assembler:
    """Just enough ARM to switch views: labels, a literal pool, and the
    instructions below. Branches and literals are resolved on build."""

    def __init__(self, origin):
        self.origin = origin
        self.items = []
        self.labels = {}
        self.literals = []

    def here(self):
        return self.origin + 4 * len(self.items)

    def label(self, name):
        self.labels[name] = self.here()

    def emit(self, item):
        self.items.append(item)

    def build(self):
        pool = self.here()
        words = []
        for at, item in enumerate(self.items):
            address = self.origin + 4 * at
            words.append(item(address, pool) if callable(item) else item)
        return words + [self.labels[v] if isinstance(v, str) else v for v in self.literals]

    @staticmethod
    def immediate(value):
        for rotate in range(16):
            rotated = ((value << (2 * rotate)) | (value >> (32 - 2 * rotate))) & 0xFFFFFFFF
            if rotated < 0x100:
                return (rotate << 8) | rotated
        raise ValueError(f"0x{value:X} can't be an immediate")

    def alu_imm(self, opcode, rd, rn, value, s=0, cond=AL):
        self.emit((cond << 28) | (1 << 25) | (opcode << 21) | (s << 20) | (rn << 16) | (rd << 12)
                  | self.immediate(value))

    def alu_reg(self, opcode, rd, rn, rm, lsl=0, s=0, cond=AL):
        self.emit((cond << 28) | (opcode << 21) | (s << 20) | (rn << 16) | (rd << 12) | (lsl << 7) | rm)

    def mov(self, rd, value, cond=AL): self.alu_imm(0xD, rd, 0, value, cond=cond)
    def mov_reg(self, rd, rm): self.alu_reg(0xD, rd, 0, rm)
    def add(self, rd, rn, value, cond=AL): self.alu_imm(0x4, rd, rn, value, cond=cond)
    def add_reg(self, rd, rn, rm, lsl=0): self.alu_reg(0x4, rd, rn, rm, lsl)
    def sub(self, rd, rn, value): self.alu_imm(0x2, rd, rn, value)
    def subs(self, rd, rn, value): self.alu_imm(0x2, rd, rn, value, s=1)
    def cmp(self, rn, value, cond=AL): self.alu_imm(0xA, 0, rn, value, s=1, cond=cond)
    def cmp_reg(self, rn, rm, cond=AL): self.alu_reg(0xA, 0, rn, rm, s=1, cond=cond)
    def tst(self, rn, value): self.alu_imm(0x8, 0, rn, value, s=1)
    def bic_reg(self, rd, rn, rm): self.alu_reg(0xE, rd, rn, rm)

    def ldr(self, rd, rn, offset=0): self.emit(0xE5900000 | (rn << 16) | (rd << 12) | offset)
    def ldr_post(self, rd, rn, step): self.emit(0xE4900000 | (rn << 16) | (rd << 12) | step)
    def str_post(self, rd, rn, step): self.emit(0xE4800000 | (rn << 16) | (rd << 12) | step)

    def ldrh(self, rd, rn, offset=0):
        self.emit(0xE1D000B0 | (rn << 16) | (rd << 12) | ((offset >> 4) << 8) | (offset & 15))

    def strh(self, rd, rn, offset=0):
        self.emit(0xE1C000B0 | (rn << 16) | (rd << 12) | ((offset >> 4) << 8) | (offset & 15))

    def b(self, label, cond=AL):
        self.emit(lambda at, pool: (cond << 28) | (0xA << 24)
                  | (((self.labels[label] - (at + 8)) >> 2) & 0xFFFFFF))

    def ldr_literal(self, rd, value):
        index = len(self.literals)
        self.literals.append(value)
        self.emit(lambda at, pool: 0xE59F0000 | (rd << 12) | (pool + 4 * index - (at + 8)))


def program(cases):
    """The ROM's code. Registers: r0 I/O, r5 keys, r10 the case, r11 1
    when Expected is shown, r12 the keys last read (0 when held)."""
    a = Assembler(ROM_BASE + 0xC0)
    a.mov(0, IO)
    a.mov(10, 0)
    a.mov(11, 0)
    a.add(6, 0, 0x100)
    a.ldrh(12, 6, KEYINPUT - 0x100)
    a.b("show")

    a.label("loop")
    a.add(6, 0, 0x100)
    a.ldrh(5, 6, KEYINPUT - 0x100)
    a.bic_reg(6, 12, 5)            # r6: keys pressed since the last read
    a.mov_reg(12, 5)
    a.mov_reg(7, 10)               # r7: the case to show
    a.tst(6, 0x10)                 # Right
    a.add(7, 7, 1, cond=NE)
    a.cmp(7, cases)
    a.mov(7, 0, cond=EQ)
    a.tst(6, 0x20)                 # Left
    a.b("left done", EQ)
    a.cmp(7, 0)
    a.mov(7, cases, cond=EQ)
    a.sub(7, 7, 1)
    a.label("left done")
    a.mov(8, 0)                    # r8: 1 while A is held
    a.tst(5, 0x01)
    a.mov(8, 1, cond=EQ)
    a.cmp_reg(7, 10)
    a.cmp_reg(8, 11, cond=EQ)
    a.b("loop", EQ)
    a.mov_reg(10, 7)
    a.mov_reg(11, 8)

    # Switch views in VBlank with the screen blanked: copy the view's
    # blocks, then at the next VBlank write its registers.
    a.label("show")
    a.label("wait 1")
    a.ldrh(1, 0, VCOUNT)
    a.cmp(1, 160)
    a.b("wait 1", NE)
    a.mov(1, 0x80)
    a.strh(1, 0, DISPCNT)
    a.ldr_literal(1, "views")
    a.add_reg(2, 11, 10, lsl=1)    # view = case * 2 + Expected
    a.add_reg(1, 1, 2, lsl=2)
    a.ldr(1, 1)
    a.ldr_post(9, 1, 4)            # Blocks to copy
    a.label("copy")
    a.ldr_post(2, 1, 4)            # Source
    a.ldr_post(3, 1, 4)            # Destination
    a.ldr_post(4, 1, 4)            # Words
    a.label("copy word")
    a.ldr_post(6, 2, 4)
    a.str_post(6, 3, 4)
    a.subs(4, 4, 1)
    a.b("copy word", NE)
    a.subs(9, 9, 1)
    a.b("copy", NE)
    a.label("wait 2")
    a.ldrh(2, 0, VCOUNT)
    a.cmp(2, 160)
    a.b("wait 2", EQ)
    a.label("wait 3")
    a.ldrh(2, 0, VCOUNT)
    a.cmp(2, 160)
    a.b("wait 3", NE)
    a.ldr_post(9, 1, 4)            # Registers to write
    a.label("write")
    a.ldr_post(2, 1, 4)            # Address
    a.ldr_post(3, 1, 4)            # Value
    a.strh(3, 2)
    a.subs(9, 9, 1)
    a.b("write", NE)
    a.b("loop")
    return a


# --- The ROM ---------------------------------------------------------------

def build():
    blobs = []                     # (name, bytes), placed after the code

    def blob(name, data):
        blobs.append((name, data))
        return name

    shared = [
        (blob("bg tiles", bg_tiles()), 0x06000000),
        (blob("bg maps", bg_maps()), 0x06000000 + 0xE000),
        (blob("obj tiles", obj_tiles()), 0x06010000),
        (blob("palettes", palettes()), 0x05000000),
    ]

    views = []                     # Per view: copies and register writes
    for number, (name, control, sprites, registers) in enumerate(CASES):
        copies = shared + [(blob(f"oam {number}", oam(sprites)), 0x07000000)]
        writes = [(BG0CNT, BG_CONTROL[0]), (BG1CNT, BG_CONTROL[1]), (BG2CNT, BG_CONTROL[2])]
        for register in (WIN0H, WIN1H, WIN0V, WIN1V, WININ, WINOUT, MOSAIC, BLDCNT, BLDALPHA, BLDY):
            writes.append((register, registers.get(register, 0)))
        writes.append((DISPCNT, control))
        views.append((copies, writes))

        picture = blob(f"expected {number}", render(control, sprites, registers))
        writes = [(BLDCNT, 0), (BG2CNT, 0), (BG2PA, 0x100), (BG2PB, 0), (BG2PC, 0), (BG2PD, 0x100),
                  (BG2X_L, 0), (BG2X_H, 0), (BG2Y_L, 0), (BG2Y_H, 0), (DISPCNT, 0x0403)]
        views.append(([(picture, 0x06000000)], writes))

    a = program(len(CASES))
    code_size = 4 * (len(a.items) + len(a.literals))
    layout = {}
    offset = 0xC0 + code_size

    def place(name, size):
        nonlocal offset
        offset = (offset + 3) & ~3
        layout[name] = ROM_BASE + offset
        offset += size

    view_records = []
    for copies, writes in views:
        view_records.append(4 + 12 * len(copies) + 4 + 8 * len(writes))
    place("views", 4 * len(views))
    for number, size in enumerate(view_records):
        place(f"view {number}", size)
    for name, data in blobs:
        place(name, len(data))

    a.labels["views"] = layout["views"]
    rom = bytearray(offset)
    struct.pack_into("<I", rom, 0, 0xEA000000 | ((0xC0 - 8) >> 2))
    rom[0xA0:0xAC] = b"RGBM EFFECTS"
    rom[0xAC:0xB0] = b"RFX1"
    rom[0xB0:0xB2] = b"00"
    rom[0xB2] = 0x96
    rom[0xBD] = (-(sum(rom[0xA0:0xBD]) + 0x19)) & 0xFF
    for i, word in enumerate(a.build()):
        struct.pack_into("<I", rom, 0xC0 + 4 * i, word)

    sizes = dict(blobs)
    for number, (copies, writes) in enumerate(views):
        struct.pack_into("<I", rom, layout["views"] - ROM_BASE + 4 * number, layout[f"view {number}"])
        record = [len(copies)]
        for name, destination in copies:
            record += [layout[name], destination, len(sizes[name]) // 4]
        record.append(len(writes))
        for register, value in writes:
            record += [IO + register, value]
        struct.pack_into(f"<{len(record)}I", rom, layout[f"view {number}"] - ROM_BASE, *record)
    for name, data in blobs:
        rom[layout[name] - ROM_BASE:layout[name] - ROM_BASE + len(data)] = data
    return bytes(rom)


if __name__ == "__main__":
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "effects.gba")
    with open(path, "wb") as file:
        file.write(build())
    print(f"Wrote {path}")
