# RetroGBm startup firmware

`startup.asm` is the source of RetroGBm’s independently written SM83 reset program.
It builds in two configurations. The code uses public hardware interface descriptions,
not third-party boot firmware, graphics or audio. It displays no logo, plays no
sound, checks no publisher for permission to start, and never writes cartridge SRAM.
The rest of RetroGBm keeps its existing GPL licence.

| Image | Size | Purpose |
| --- | ---: | --- |
| `retrogbm-cgb.bin` | 2304 bytes | Used by the Windows and Android CGB core for both colour and monochrome cartridges. The hole at `$0100–$01FF` is padding, not mapped memory. |
| `retrogbm-dmg.bin` | 256 bytes | Original program for a physical-DMG register profile. The core has a physical-DMG profile (256-byte overlay and DMG-only I/O) used by tests. The stock apps still select physical CGB hardware for all GB/GBC games; this adds no menu option. |

With **Skip Boot ROM** disabled, the CPU runs from reset at `$0000`, clears VRAM/OAM
with the LCD off, initialises a silent audio mixer, sets the interrupt and LCD
state, and selects the cartridge’s colour mode from header bit 7. On monochrome
cartridges the CGB program sets X-coordinate sprite priority and its four-shade
slate palette before locking out colour registers. The instruction across
`$00FE–$00FF` disables the overlay through bit 0 of `$FF50`. Its next fetch is
from cartridge address `$0100`, not a host-injected jump.
The two CGB windows (and only those windows) are mapped until the lock.

With **Skip Boot ROM** enabled (still the default), the core starts at the same
cartridge entry point without running the program. CPU identity, interrupts,
banks, mixer and display registers follow the same profile. The established
fast-start divider seeds are preserved. Both programs reset DIV and then count
time using SM83 instructions; the DMG also aligns LCD startup and the divider.
Channel 1 is active but silent (NR52=$F1, digital samples zero), with no
jingle or waveform played. This is a short functional handoff, not a cycle-by-cycle
reproduction of a historical boot sequence or expired power-up memory. The project
does not emulate undocumented PGB/test modes here. The separate, pre-existing
**CGB Colours for DMG Games** display feature still applies its host-side
per-title palette selection on handoff (or renders grayscale when disabled).
Those existing host tables are not included in either assembled image.

Gameplay saves and battery file formats are independent of the compiled firmware.
New **v5** save states store the actual overlay and colour-mode latches; a state
taken mid-new-boot can be resumed under either current startup preference.
**v2–v4** gameplay states are restored with cartridge memory mapped: those
versions could persist a “mapped” flag for a whole game even when startup
was skipped. A state actually taken *inside the removed firmware* cannot resume
that firmware. The user’s old files are not rewritten by loading them. As with
other new state versions, old emulator builds cannot read v5 states.

## Build and verify

Normal app builds need only the committed generated C++ header. To regenerate
from source, use Python 3.9+ and the official [RGBDS 1.0.0 release](https://github.com/gbdev/rgbds/releases/tag/v1.0.0)
(`rgbasm` and `rgblink` on PATH). Run these from the repository root:

```sh
python3 CgbCore/Boot/build.py                 # regenerate Bootrom.h
python3 CgbCore/Boot/build.py --check --bin-dir boot-output
python3 Tests/BootStartup/run.py --mooneye    # C++20 compiler, synthetic cartridges + 21 existing MIT hardware diagnostic runs
```

The shipped binaries do not need the assembler or a user-supplied firmware
dump. The Windows/Android app loader’s existing file-format check is separate:
it accepts a supported, complete logo-free homebrew cartridge with a valid
header checksum. Its optional header-inspector match uses a fingerprint,
not an embedded image.

Rebuild the actual EXE/APK/AAB from the reviewed revision, then inspect the
**exact distribution artifacts**, not the setting or source alone:

```sh
python3 CgbCore/Boot/check_distribution.py --expect-cgb boot-output/retrogbm-cgb.bin path/to/RetroGBm.exe
python3 CgbCore/Boot/check_distribution.py --expect-cgb boot-output/retrogbm-cgb.bin path/to/app-release.apk
```

The checker tests every byte offset for the **two known complete historical
images**; ZIP/APK/AAB members are scanned after decompression. With
`--expect-cgb`, each packaged `libretrogbm.so` (or each raw binary specified)
must also contain the complete authored CGB image. It is not a search for
fragments or a general rights audit. The existing build workflow now runs
the negative check on its Windows executable and Android release APK. This change
does not modify existing releases, repository history, GBA BIOS HLE, or the
separate GBA header inspector. Verify other bundled assets independently.

Hardware references: [Pan Docs: cartridge handoff and initial state](https://gbdev.io/pandocs/Power_Up_Sequence.html#console-state-after-boot-rom-hand-off),
[CGB controls](https://gbdev.io/pandocs/CGB_Registers.html),
[palette ports](https://gbdev.io/pandocs/Palettes.html),
[Mooneye hardware observations](https://github.com/Gekkio/mooneye-test-suite),
and [Game Boy: Complete Technical Reference, §7](https://gekkio.fi/files/gb-docs/gbctr.pdf).
The [historical firmware MD5s](https://docs.libretro.com/library/gambatte/#bios) are
identification data for the release check; those images are not inputs to the build.
