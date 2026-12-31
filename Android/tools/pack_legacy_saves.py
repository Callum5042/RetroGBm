#!/usr/bin/env python3
"""Build a v1 RetroGBm save archive from a copy of an older Android Documents directory.
Read-only on input; refuses to replace any existing output file. Python 3.8+; stdlib only.
"""
import argparse
from pathlib import Path
import zipfile

MAGIC = b"RetroGBm save backup v1\n"
MiB = 1024 * 1024


def valid_leaf(name):
    return (name not in {"", ".", ".."} and len(name) <= 255 and
            not any(c in "\\:" or ord(c) < 32 or 127 <= ord(c) <= 159 for c in name))


def valid_rom(name):
    return valid_leaf(name) and name.lower().endswith((".gb", ".gbc", ".gba"))


def legacy_files(docs):
    batteries, states = docs / "RomData", docs / "SaveStates"
    for folder in (batteries, states):
        if folder.is_symlink():
            raise ValueError("A save directory is a symbolic link")
    if batteries.is_dir():
        for f in batteries.iterdir():
            rom, _, ext = f.name.rpartition(".")
            if (valid_leaf(f.name) and valid_rom(rom) and
                    ext == ("sav" if rom.lower().endswith(".gba") else "save")):
                yield f
    if states.is_dir():
        for game in states.iterdir():
            if not valid_rom(game.name) or not game.is_dir():
                continue
            if game.is_symlink():
                raise ValueError("A save-state folder is a symbolic link")
            for f in game.iterdir():
                if valid_leaf(f.name) and f.name.endswith(".state") and len(f.name) > 6:
                    yield f


def pack(docs, out):
    count = size = 0
    # Print success only after reopening and checking the complete zip.
    with out.open("xb") as target:
        try:
            with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as z:
                z.writestr("RetroGBm-saves.txt", MAGIC)
                names = set()
                for f in legacy_files(docs):
                    if f.is_symlink():
                        raise ValueError("A save is a symbolic link")
                    if not f.is_file():
                        continue
                    name = f.relative_to(docs).as_posix()
                    if name.lower() in names:
                        raise ValueError("Two saves differ only by case")
                    names.add(name.lower())
                    n = f.stat().st_size
                    size += n
                    if n > 16 * MiB or size > 256 * MiB or len(names) > 4096:
                        raise ValueError("Saves exceed the app's backup size limit")
                    z.write(f, name)
                    count += 1
                if not count:
                    raise ValueError("No legacy battery saves or state files found")
            target.flush()
        except BaseException:
            target.close()
            out.unlink()
            raise
    with zipfile.ZipFile(out) as z:
        if z.testzip() is not None or z.read("RetroGBm-saves.txt") != MAGIC:
            raise IOError("Could not verify the completed archive")
    return count


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("documents", type=Path, help="Directory containing RomData and/or SaveStates")
    parser.add_argument("output", type=Path, help="New ZIP file, outside the input directory")
    args = parser.parse_args()
    if not args.documents.is_dir() or args.documents.is_symlink():
        parser.error("Expected a local copy of the old app's Documents directory")
    if args.documents.resolve() in args.output.resolve().parents:
        parser.error("Write the ZIP outside the copied Documents directory")
    try:
        count = pack(args.documents, args.output)
    except (OSError, ValueError, zipfile.BadZipFile) as e:
        parser.exit(1, "Backup failed: %s\n" % e)
    print("Wrote and verified %s save file(s). Keep the original copied folders too." % count)
