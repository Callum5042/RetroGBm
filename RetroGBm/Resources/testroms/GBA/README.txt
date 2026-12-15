Built from https://github.com/mgba-emu/suite at e6942030d25ffe3ba76c72b73a86da073ec857cc using devkitpro/devkitarm.
Built from https://github.com/jsmolka/gba-tests at a7113b67e63f83a9b321696ddd7042ccfad6c881 using FASMARM. All 13 binaries match upstream.
Start with mgba/suite.gba for the combined suite. The jsmolka/unsafe tests have inconsistent hardware results. See its README.
retrogbm/mode5.gba is built by retrogbm/make_mode5.py (Python 3, no ARM toolchain). It shows GBA bitmap mode 5; the script describes what it draws and which keys change it.
retrogbm/effects.gba is built by retrogbm/make_effects.py the same way. It tests windows and colour special effects: each case shows the PPU's picture, and holding A shows the picture the script works out from GBATEK, which should match. The script lists the cases.
