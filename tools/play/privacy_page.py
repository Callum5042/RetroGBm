#!/usr/bin/env python3
"""Emit the public policy from the same text shipped in Android, or check for drift."""
import argparse
from html import escape
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "Android/app/src/main/assets/legal/privacy.txt"
OUT = ROOT / "distribution/play/privacy.html"
HEADINGS = {"Playing on your device", "Optional Link Play", "Storage, backup and removal", "Questions"}
def page():
    title, *paragraphs = SOURCE.read_text(encoding="utf-8").strip().split("\n\n")
    blocks = []
    for paragraph in paragraphs:
        tag = "h2" if paragraph in HEADINGS else "p"
        s = escape(paragraph)
        url = "https://github.com/Callum5042/RetroGBm/issues"
        s = s.replace(url, '<a href="' + url + '">' + url + '</a>')
        blocks.append(f"<{tag}>{s}</{tag}>")
    return ("<!doctype html>\n<html lang=\"en\"><meta charset=\"utf-8\">\n"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
            f"<title>{escape(title)}</title>\n"
            "<style>body{font:1.1rem/1.6 system-ui,sans-serif;max-width:46rem;margin:2rem auto;padding:0 1rem;"
            "color:#181e22;background:#fff}h1,h2{line-height:1.25}a{overflow-wrap:anywhere}</style>\n"
            f"<main><h1>{escape(title)}</h1>\n" + "\n".join(blocks) + "\n</main></html>\n")
if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    result = page().encode()
    if args.check:
        if not OUT.is_file() or result != OUT.read_bytes(): raise SystemExit("Regenerate distribution/play/privacy.html")
        print("Published-file source agrees with the in-app policy.")
    else: OUT.write_bytes(result)
