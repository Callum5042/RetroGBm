# Google Play release candidate

All Android builds use the same application ID (`com.retrogbm`), min SDK 29 and target/compile SDK 36. The release build **is unsigned** on a developer machine and in PRs. Gradle never receives the upload key. The debug build is still a normal Android debug build; release features are not silently enabled for CI.

## Continuous verification (no secrets)

The Android job in **MSBuild** checks out the PR or master, installs JDK 17, SDK 36, Build Tools 35.0.0, CMake 3.22.1 and NDK 27.0.12077973, runs release unit tests and fatal release lint checks, and builds the release APK and AAB. It then validates the AAB with pinned bundletool 1.18.2:

- release manifest, app ID, min/target SDK, and non-debuggability;
- four emulator ABIs, 16 KiB ELF load alignment of the emulator itself and every native dependency on 64-bit ABIs (32-bit dependencies may use 4 KiB);
- 16 KiB bundle packaging instruction, and actual ZIP alignment of generated split APKs;
- signing the AAB with a disposable CI key and refusing a wrong certificate or already signed input;
- installing those same device-specific splits with bundletool on a clean API 36, 16 KiB x86_64 emulator, cold-starting the launcher and checking that the empty game library is rendered without an intervening permission screen or process crash.

The disposable keys and resulting test APKs/AAB are never uploaded. PRs and pushes **cannot sign a Play release**. The smoke test uses no ROMs or saved games. It is not an ARM hardware or gameplay test and cannot clear Play Console policy checks.

## One-time signing setup (account owner)

1. Enrol the app in **Play App Signing** when setting up its first Play release. Prefer a Google-managed *app signing* key. Create a separate **upload key** for this workflow; if the app already has a registered upload certificate, use its existing matching key instead. Do not send either private key, its passwords or its base64 data in chat. Creating a new random key for each release, or using the Android debug key, is not supported.
2. Example using JDK 17 locally (PowerShell or a shell with `keytool` on PATH). Choose a path **outside the repo** and a strong password when prompted:

   ```text
   keytool -genkeypair -v -keystore retrogbm-upload.p12 -storetype PKCS12 -alias retrogbm-upload -keyalg RSA -keysize 3072 -validity 10000
   keytool -list -v -keystore retrogbm-upload.p12 -alias retrogbm-upload
   keytool -exportcert -rfc -keystore retrogbm-upload.p12 -alias retrogbm-upload -file retrogbm-upload-cert.pem
   ```

   Back up the keystore and password securely and separately. The PEM is the **public** certificate. Use the printed SHA-256 fingerprint of the *upload certificate*, not Google's app-signing certificate. The PKCS12 example uses the same store and key passwords.
3. Create the GitHub Actions **environment** named `play-signing`. Restrict deployment branches to the trusted `master` branch and configure required reviewers before adding secrets. Store these as **environment secrets**, not repo-wide secrets. Enter the two passwords via the GitHub UI or an interactive `gh secret set` prompt, never in a shell command line or workflow log:

   | Name | Value |
   | --- | --- |
   | `ANDROID_UPLOAD_KEYSTORE_BASE64` | Single-line base64 of the complete upload keystore; treat as private |
   | `ANDROID_UPLOAD_KEY_ALIAS` | e.g. `retrogbm-upload` |
   | `ANDROID_UPLOAD_STORE_PASSWORD` | Keystore password |
   | `ANDROID_UPLOAD_KEY_PASSWORD` | Private-key password |
   | `ANDROID_UPLOAD_CERT_SHA256` | **Environment variable**, not a password. The expected 64 hex digits; colons are accepted. |

   PowerShell example for transferring the keystore directly to GitHub without printing or writing the encoded secret:

   ```powershell
   [Convert]::ToBase64String([IO.File]::ReadAllBytes((Resolve-Path .\retrogbm-upload.p12))) | gh secret set ANDROID_UPLOAD_KEYSTORE_BASE64 --repo Callum5042/RetroGBm --env play-signing
   ```

   Linux/macOS alternative: `base64 < retrogbm-upload.p12 | tr -d '\n' | gh secret set ANDROID_UPLOAD_KEYSTORE_BASE64 --repo Callum5042/RetroGBm --env play-signing`.

## Create the upload artifact (no publication)

- Merge the separate GB/GBC boot firmware replacement and its distribution check before signing. This PR changes the release plumbing; **it does not replace the firmware**. The signing workflow checks the packaged AAB for the old firmware and stops if the checker is unavailable or detects it.
- In `app/build.gradle.kts`, update `versionName` and set `versionCode` to a number **higher than every version ever uploaded to this Play app** before each new upload. The current branch increments the old sideload code 26110; it cannot know your Play Console history.
- Run **Actions → Prepare Play upload (no publishing) → Run workflow → master**. The build job has no signing secrets. Only after verification does the separate protected environment job receive the stored upload key. It signs the exact AAB from the same workflow run and verifies the signer's identity before producing the download. A missing secret, wrong key or debug signer fails rather than falling back.
- Download `RetroGBm-play-upload-<commit>` (retained 7 days) and extract `RetroGBm-play.aab`. Check the **upload certificate** in Play Console against the configured SHA-256. The workflow does not upload to Play, change tracks, roll out a release or create Google credentials.
- Test the Play-delivered build on Internal Testing, including an Android 16/16 KiB device, ROM selection, save/load, rotation, system Back and edge-to-edge touch controls. Use a licensed homebrew ROM. This PR does **not** change GBA feature gating.
- Existing GitHub sideload APKs were signed with a debug certificate. A differently signed Play build generally cannot update those installs in place. **Back up and verify saved games before uninstalling.** Keep the previous installation if there is no tested export/import path. Never put the upload key in an APK or treat an upload-key sideload APK as an update for Play installs.

[Target API policy](https://support.google.com/googleplay/android-developer/answer/11926878) · [Play App Signing](https://developer.android.com/studio/publish/app-signing) · [16 KiB support and checks](https://developer.android.com/guide/practices/page-sizes)
