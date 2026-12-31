#!/usr/bin/env python3
"""Check a FINAL .aab or .apk, not a build directory. Narrow gate, not Play approval."""
import argparse
import hashlib
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("package", type=Path)
p.add_argument("--gba-reference", type=Path, default=ROOT/"RetroGBm/Resources/testroms/GBA/mgba/suite.gba",
               help="native test fixture, never put this file in app assets")
args = p.parse_args()
field = args.gba_reference.read_bytes()[4:160]
# This is a file identifier; not a data integrity or authenticity check.
fingerprint = 0xcbf29ce484222325
for byte in field: fingerprint = ((fingerprint ^ byte) * 0x100000001b3) & ((1 << 64) - 1)
if len(field) != 156 or fingerprint != 0xa486c96c34b7ed76: raise SystemExit("Wrong diagnostic reference")
with ZipFile(args.package) as z:
    aab = args.package.suffix.lower() == ".aab"
    if not aab and args.package.suffix.lower() != ".apk": raise SystemExit("Expected APK/AAB")
    prefix = "base/" if aab else ""
    names = z.namelist()
    required = {prefix+"assets/legal/"+s+".txt" for s in ("privacy", "notices")}
    if required - set(names): raise SystemExit("Missing packaged legal assets")
    for n in required:
        canonical = ROOT / "Android/app/src/main/assets/legal" / Path(n).name
        if z.read(n) != canonical.read_bytes(): raise SystemExit("Stale legal asset: "+n)
    native = [n for n in names if n.startswith(prefix+"lib/") and n.endswith(".so")]
    if not native: raise SystemExit("No native libraries found; wrong artifact")
    for n in names:
        if n.lower().endswith((".gb",".gbc",".gba")): raise SystemExit("Cartridge unexpectedly packaged: "+n)
        if n in native or "/assets/" in "/"+n:
            if field in z.read(n): raise SystemExit("Embedded GBA header artwork: "+n)
    print(f"PASS: current legal text, no loose cartridges, no GBA header bitmap in {len(native)} native libraries or asset files.")
print("Artifact SHA-256:",hashlib.sha256(args.package.read_bytes()).hexdigest())
