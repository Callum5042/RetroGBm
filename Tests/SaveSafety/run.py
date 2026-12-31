#!/usr/bin/env python3
"""Build and exercise the real GB and GBA save backends; no SDK, third-party emulator or game is needed."""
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
    args = parser.parse_args()
    if not 1 <= args.jobs <= 64:
        parser.error('--jobs must be 1 to 64')
    with tempfile.TemporaryDirectory(prefix='retrogbm-saves-') as scratch:
        scratch = Path(scratch)
        build = args.build_dir.resolve() if args.build_dir else scratch / 'build'
        build.mkdir(parents=True, exist_ok=True)
        sources = sorted(p for p in (ROOT / 'CgbCore/Source').rglob('*.cpp') if p.name != 'Pch.cpp') + sorted((ROOT / 'GbaCore/Source').rglob('*.cpp')) + [HERE / 'save_safety.cpp']
        cxx = shlex.split(os.environ.get('CXX', 'cl' if os.name == 'nt' else 'c++'))
        msvc = Path(cxx[-1]).stem.lower() in ('cl', 'clang-cl')
        inc = [ROOT / 'GbaCore/Include', ROOT / 'CgbCore/Include', ROOT / 'CgbCore/External']
        flags = (['/nologo', '/std:c++20', '/EHsc', '/O2', '/bigobj', '/utf-8'] + ['/I' + str(i) for i in inc] if msvc else
                 ['-std=c++20', '-O1', '-pthread'] + ['-I' + str(i) for i in inc])
        def compile_one(src):
            obj = build / ('_'.join(src.relative_to(ROOT).with_suffix('').parts) + ('.obj' if msvc else '.o'))
            subprocess.run(cxx + flags + (['/c', str(src), '/Fo' + str(obj)] if msvc else ['-c', str(src), '-o', str(obj)]), check=True)
            return str(obj)
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            objects = list(pool.map(compile_one, sources))
        binary = build / ('save_safety.exe' if os.name == 'nt' else 'save_safety')
        subprocess.run(cxx + objects + (['/nologo', '/Fe' + str(binary)] if msvc else ['-pthread', '-o', str(binary)]), check=True)
        subprocess.run([binary, scratch], check=True)
        if args.build_dir:
            print('Built:', binary)


if __name__ == '__main__':
    main()
