# Beacon Ferry: an original review cartridge

A silent 32 KiB monochrome game authored specifically for RetroGBm. No commercial game, firmware, logo, music or external art is used. The manufacturer logo field is deliberately blank. Works in RetroGBm with its default direct startup; a real manufacturer boot ROM may refuse it. This cartridge and its source are GPL-3.0 under this repository's LICENSE. They are review materials, not Android runtime assets.

1. Provide the tagged release's `BeaconFerry.gb` download and these steps in Play Console's review instructions. Test that the URL works signed out and use that exact URL; don't send a debug APK or commercial ROM. A website hosted separately must use the same approved binary.
2. Download the cartridge on the test device. In RetroGBm choose the **Load ROM** (open-file) button and select the file in Android's picker. Alternatively choose a folder containing it and open **BEACON FERRY**. No account or sign-in is needed.
3. The ferry starts by the pier. Use the D-pad to guide it to the buoy. When it reaches the buoy, the next goal switches sides. Pause, save a state, move the ferry, and restore the state. Link Play is optional and is not demonstrated by this cartridge.

Regenerate with Python 3 and RGBDS 1.0.x (`rgbasm`, `rgblink` on PATH): `python3 build.py`. A prebuilt copy is supplied to avoid requiring reviewers to install build tools.

SHA-256: `c973838ae644384edffb8bf5ec2987e14d99257517093993491411667c1dc0d5`.
