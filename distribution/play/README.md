# RetroGBm • Google Play handover

Release scope: Android GB/GBC only. GBA is behind the existing debug-only feature flag; do not advertise or enable it in production. This folder is not an Android asset source. Nothing here is a signed upload, a live website or a completed Play declaration.

## Store listing copy (English)

**Name:** RetroGBm

**Short description:** Play your own GB and GBC games with save states, rewind and local link play.

**Full description:**

Bring your own compatible GB or GBC game files. Choose a folder, browse the games on your device and mark favourites so they're easy to find next time.

Save a state before a tricky jump, rewind a mistake, or fast-forward a familiar stretch. Choose monochrome colourisation and optional borders where supported. No account is needed.

For two-player games with link support, connect directly to another trusted player's device on a private network. Link Play is optional and unencrypted.

RetroGBm is an independent, open-source emulator. Games are not included. Use homebrew or other game files you have permission to use.

## Assets and reviewer access

- 512 × 512, 32-bit PNG store icon, ≤1 MB. The current launcher art is a handheld outline, not proof of rights to that design. Prefer an original RetroGBm mark, with no manufacturer's logo, copied console trade dress or game box art.
- Feature graphic: 1024 × 500 JPEG or 24-bit PNG without alpha; use original art, not a commercial game's screenshot. Never imply endorsement or use pricing, rankings or promotional badges.
- At least two real Android screenshots in the proper phone slot. Capture a release-equivalent build: library featuring **Beacon Ferry**, active gameplay and the save-state UI. Use clean profile data, no private IPs, filenames, personal names or third-party box art. Official phone limits: PNG/JPEG, 320–3840 px per dimension, longest dimension ≤2× shortest. Four gameplay shots in 16:9 or 9:16, at least 1080p, qualify for some game placements. Provide tablet assets if targeting those promotional placements. No simulated or desktop screenshots are provided as phone captures.
- Review has no sign-in or subscription. Provide a public, signed-out working link to the original [32 KiB Beacon Ferry cartridge and instructions](reviewer/README.md) as an alternate to commercial copyrighted content. Include this in reviewer notes; don't silently bundle demo/test assets in users' APKs. Save/rewind can be tested without multiplayer. Link Play uses two compatible sessions and a game that supports it.
- Publish a matching, publicly accessible tag/source archive and notices for the actual distributed build; check the runtime dependency report, merged licences and actual AAB. Make corresponding source available to GPL recipients in accordance with your chosen distribution method. Review game screenshots, packaged firmware, palettes and every asset's provenance separately; a logo-free build isn't a rights clearance.

## Owner steps before submitting

1. **Public privacy page:** publish [privacy.html](privacy.html) to a permanent HTTPS URL on your website (suggested path `/privacy.html`), with no login, region lock, edit permissions or PDF. It uses the exact offline policy from Settings → About RetroGBm. Set a monitored support email under the Play listing's App support and confirm private enquiries reach you. Put the **tested live URL**, not this repository file, in Play Console. If you change the app, source text or contact method, regenerate both versions with `python3 tools/play/privacy_page.py`.
2. **Data safety:** confirm all libraries in the final signed build. The app has no accounts, billing, developer server, ads, analytics or crash uploader identified in the reviewed source. Storage Access Framework reads only files selected by the player. ROM paths and fingerprints, profile, history, preferences and saves processed only on device are not by themselves developer collection. System backup and any user-selected document provider are distinct from developer-operated sync. Do not make the claim “nothing leaves the device.”
3. **Optional Link Play:** only when a user hosts/joins, the peer sees a network address and receives game-controlled bytes (potentially player names, scores or trades). No RetroGBm relay. The peer could retain them. Treat off-device gameplay data as **optional, app functionality** when it fits a Play data type, e.g. other user-generated content or in-app activity depending on the supported game's payload. Look at the actual final form and assess IP addresses by their use, not merely because TCP uses them (no location inference here). A specific user-initiated transfer users reasonably expect may qualify for the **sharing** exception; do not automatically apply that exception to **collection**. Don't promise ephemeral processing at the peer or that all transfers are encrypted. If you decide the only off-device transfers fall outside reportable data types, record that reasoning, not a general claim that there is no network. The Android permissions and disclosures are not the form itself.
4. **App content:** ads **No**; app access **no login/credentials**; no paid items or gambling features identified. No account creation/deletion flow; local data deletion is available through Android storage settings; recent peers can be erased separately. Declare any features added after this audit. Complete the live IARC questionnaire based on the emulator as shipped, no included commercial games, no chat or public user feeds, but note direct multiplayer exchange where asked. Do not infer a guaranteed age rating or choose an older target audience solely to avoid Families requirements. Owner chooses actual intended age groups and territories. Add reviewer notes and your contact details.
5. **Release checks:** sideload a release-equivalent signed build on API 36 and a supported older Android device; verify first run, file/folder picker, save → restart → load, rewind, optional trusted LAN connection, disconnect and history clearing, and that GBA isn't offered. Verify no commercial ROMs or proprietary boot images inside the AAB; verify native 16 KiB alignment, signing certificate, version code and Play Console pre-launch report separately. Publish neither app nor production rollout from this checklist. For a personal developer account created after 13 Nov 2023, check whether the closed-test requirement applies (at least 12 opted-in testers for 14 continuous days, then apply for production access); verify against the account's Console.

Primary references: [User Data and privacy policy](https://support.google.com/googleplay/android-developer/answer/10144311), [Data safety definitions and exceptions](https://support.google.com/googleplay/android-developer/answer/10787469), [graphics and screenshots](https://support.google.com/googleplay/android-developer/answer/9866151), [app content declarations](https://support.google.com/googleplay/android-developer/answer/9859455), [personal-account production access](https://support.google.com/googleplay/android-developer/answer/14151465), [Android backup behaviour](https://developer.android.com/identity/data/autobackup). Use the current form for the owner declaration; this is an engineering inventory, not a legal determination.

For each generated AAB run `python3 tools/play/check_package.py path/to/app-release.aab`. It checks both legal assets against their canonical text and looks for known GBA header art in native libraries and assets, plus loose cartridge files. Use the separate GB/GBC firmware distribution gate too. These are narrow checks, not evidence the APK is signed, safe, complete or Play-approved.
