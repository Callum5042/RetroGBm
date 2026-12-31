# Moving Android saves between signers or devices

**Back up before uninstalling.** A release signed by the Play app-signing key cannot be installed over a same-package APK signed by a different (including debug) key. Uninstalling removes app-specific external files too. Android Auto Backup is not a substitute for a verified copy; do not assume a differently signed install can restore it.

## If the installed version has Export saves

1. Finish the game and return to the RetroGBm library. In the overflow menu choose **Export saves…** and select Downloads, a flash drive or another location **outside** the app-specific directory. You choose who can see it. Wait for the count of exported files.
2. Before changing installs, verify a copy. On a computer, `python -m zipfile -t RetroGBm-saves.zip` checks the full ZIP and CRCs. Open the ZIP to confirm it actually includes the expected battery saves and state slots. Ideally import on a second device and load a game there. Keep a second copy.
3. Install the new app. From its library choose **Import saves…** before playing. Existing different saves are **never overwritten**; identical files can be imported again. The entire archive is validated and checked for conflicts before new files are published. A process kill can leave complete new files only; retry the import to finish. Keep the archive until you have loaded your saves.
4. Select your ROM folder again. Battery and state paths keep the original ROM filename, so keep each ROM's filename unchanged. Different ROMs with identical filenames still share the same save paths; use distinct names for different games or revisions before starting them. No automatic renaming or content-hash migration is performed.

This transfer includes battery saves and save states, not game ROMs, profile data (cheats, favourites, play history), settings, recent link hosts or folder grants. It requires no broad storage permission. The archive is **not encrypted**; it may reveal game titles or progress. Select a trusted destination and import only your own backups. This moves data across RetroGBm Android installs, not across arbitrary save-state versions or emulator formats.

## If the installed sideloaded version has no Export option

An in-place bridge build can add Export **only if its APK is signed with the same certificate as the installed APK, with a compatible version code and package name**. A new or recreated debug keystore does not satisfy this. When different CI runners made ephemeral keys, one bridge APK cannot update every old install. Do not uninstall an old app to install a bridge.

Alternatively, while the old app is still installed, close it and use a trusted computer and Android's Platform Tools if the device permits access. Copy (do not move) the existing saves. With USB debugging authorised, from an empty directory:

```sh
mkdir old-documents
adb pull /sdcard/Android/data/com.retrogbm/files/Documents/RomData old-documents/RomData
adb pull /sdcard/Android/data/com.retrogbm/files/Documents/SaveStates old-documents/SaveStates
python Android/tools/pack_legacy_saves.py old-documents RetroGBm-saves.zip
```

One directory may legitimately be absent if you have never made that type of save. Investigate any unexpected missing directory or permission error **before** uninstalling; scoped storage varies by device and a release APK with a debug signer is not necessarily debuggable. Do not rely on `run-as`, `adb backup`, changing certificates, or overwriting an existing install. If you cannot read the files and have no matching-signer bridge, keep the working old install.

The helper reads only existing `RomData/<rom>.save` (GB/GBC), `RomData/<rom>.sav` (GBA) and `SaveStates/<rom>/<slot>.state` files. It refuses to replace an existing output ZIP. Keep the raw copied folders as well. Recheck the files as above; then use **Import saves…** in the new version. No code or firmware needs to be extracted from a ROM.
