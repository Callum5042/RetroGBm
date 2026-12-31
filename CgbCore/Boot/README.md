# Startup firmware

`startup.asm` is RetroGBm’s own SM83 reset program. It clears video memory,
starts the display and silent audio mixer, then unmaps itself at $00FE so
the next instruction comes from the cartridge at $0100. It contains no
logo or jingle and does not require an external firmware file.

Windows and Android use the CGB hardware profile for both GB and GBC games.
A monochrome cartridge running on a CGB is not physical DMG hardware:
the boot registers and PPU interrupt timing differ. The separate DMG
profile is exercised by the bundled Mooneye diagnostics. Skip Boot ROM
remains the default and takes effect on the next reset. Old gameplay save
states still load; a snapshot inside the removed firmware cannot resume it.

The normal build includes the committed `Bootrom.h`. After editing the
assembly, install [RGBDS 1.0.0](https://github.com/gbdev/rgbds/releases/tag/v1.0.0)
and run `python3 CgbCore/Boot/build.py` (or `--check` to verify).
CI checks the built EXE and Android packages for the two complete
[legacy firmware fingerprints](https://docs.libretro.com/library/gambatte/#bios).
Hardware references: [Pan Docs](https://gbdev.io/pandocs/Power_Up_Sequence.html)
and [Mooneye](https://github.com/Gekkio/mooneye-test-suite).
