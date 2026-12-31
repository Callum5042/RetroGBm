#!/usr/bin/env python3
"""Build and exercise the normal CgbCore entry points; no SDK, third-party emulator or game is needed."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, help='keep the test executable here for additional diagnostics')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--check-generator', action='store_true', help='also reassemble the checked-in header (requires RGBDS 1.0.0 on PATH)')
    parser.add_argument('--mooneye', action='store_true', help='run the 21 boot, bus, timer and PPU probes against the relevant hardware models')
    args = parser.parse_args()
    if not 1 <= args.jobs <= 64:
        parser.error('--jobs must be 1 to 64')
    if args.check_generator:
        subprocess.run([sys.executable, ROOT / 'CgbCore/Boot/build.py', '--check'], check=True)
    with tempfile.TemporaryDirectory(prefix='retrogbm-boot-') as scratch:
        scratch = Path(scratch)
        build = args.build_dir.resolve() if args.build_dir else scratch / 'build'
        build.mkdir(parents=True, exist_ok=True)
        sources = sorted(p for p in (ROOT / 'CgbCore/Source').rglob('*.cpp') if p.name != 'Pch.cpp') + [HERE / 'boot_startup.cpp']
        cxx = shlex.split(os.environ.get('CXX', 'cl' if os.name == 'nt' else 'c++'))
        msvc = Path(cxx[-1]).stem.lower() in ('cl', 'clang-cl')
        inc = [ROOT / 'CgbCore/Include', ROOT / 'CgbCore/External']
        flags = (['/nologo', '/std:c++20', '/EHsc', '/O2', '/bigobj', '/utf-8'] + ['/I' + str(i) for i in inc] if msvc else
                 ['-std=c++20', '-O1', '-pthread'] + ['-I' + str(i) for i in inc])
        def compile_one(src):
            obj = build / ('_'.join(src.relative_to(ROOT).with_suffix('').parts) + ('.obj' if msvc else '.o'))
            subprocess.run(cxx + flags + (['/c', str(src), '/Fo' + str(obj)] if msvc else ['-c', str(src), '-o', str(obj)]), check=True)
            return str(obj)
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            objects = list(pool.map(compile_one, sources))
        binary = build / ('boot_startup.exe' if os.name == 'nt' else 'boot_startup')
        subprocess.run(cxx + objects + (['/nologo', '/Fe' + str(binary)] if msvc else ['-pthread', '-o', str(binary)]), check=True)
        subprocess.run([binary, scratch], check=True)
        if args.mooneye:
            root = ROOT / 'RetroGBm/Resources/testroms/Gekkio'
            # Same immutable, MIT-licensed cartridge, both startup paths. A DMG cartridge
            # running on a CGB is not the same machine as a physical DMG.
            names = ['misc/boot_regs-cgb', 'misc/boot_div-cgbABCDE', 'misc/boot_hwio-C', 'misc/ppu/vblank_stat_intr-C',
                     'acceptance/ppu/intr_2_mode3_timing', 'acceptance/ppu/stat_irq_blocking',
                     'acceptance/ppu/intr_2_oam_ok_timing', 'acceptance/timer/tima_reload', 'acceptance/add_sp_e_timing']
            probes = [(mode, name) for name in names for mode in ('boot', 'skip')]
            probes += [('dmg', 'acceptance/' + name) for name in ('boot_regs-dmgABC', 'boot_hwio-dmgABCmgb', 'boot_div-dmgABCmgb')]
            for mode, name in probes:
                subprocess.run([binary, '--mooneye', mode, root / (name + '.gb')], check=True)
            print(f'Passed all {len(probes)} diagnostic runs.')
        if args.build_dir:
            print('Built:', binary)


if __name__ == '__main__':
    main()
