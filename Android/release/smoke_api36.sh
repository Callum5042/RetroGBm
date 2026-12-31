#!/usr/bin/env bash
# Only run on a disposable emulator. No ROMs, user storage, external accounts or signing secrets.
set -euo pipefail
apks=${1:?Usage: smoke_api36.sh test.apks bundletool.jar}
bt=${2:?Missing bundletool jar}
adb="${ANDROID_HOME:?}/platform-tools/adb"
component=com.retrogbm/.activities.HomeActivity
[[ "$("$adb" shell getprop ro.kernel.qemu | tr -d '\r')" == 1 ]] || { echo "Refusing a non-emulator" >&2; exit 1; }
[[ "$("$adb" shell getprop ro.build.version.sdk | tr -d '\r')" == 36 ]] || { echo "Expected API 36" >&2; exit 1; }
[[ "$("$adb" shell getconf PAGE_SIZE | tr -d '\r')" == 16384 ]] || { echo "Expected 16 KiB pages" >&2; exit 1; }
if "$adb" shell pm path com.retrogbm | grep -q '^package:'; then
    echo "The smoke test requires a clean install" >&2; exit 1
fi
java -jar "$bt" install-apks --apks="$apks" --adb="$adb"
installed=$("$adb" shell pm path com.retrogbm)
grep -q '/base.apk' <<< "$installed"
grep -q '/split_.*\.apk' <<< "$installed"
"$adb" logcat -b crash -c
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
"$adb" shell am start -W -S -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n "$component" > "$tmp/launch"
cat "$tmp/launch"
grep -Eq '^Status: ok[[:space:]]*$' "$tmp/launch"
# Wait for Compose to finish drawing; if permissions or an error dialog obscures the
# launcher, checking the process/intent result alone would falsely pass this test.
ok=false
for _ in {1..8}; do
    if "$adb" shell uiautomator dump /data/local/tmp/retrogbm-window.xml >/dev/null &&
       "$adb" pull /data/local/tmp/retrogbm-window.xml "$tmp/window.xml" >/dev/null &&
       grep -qF 'Choose your games folder' "$tmp/window.xml"; then
        ok=true; break
    fi
    sleep 1
done
"$adb" logcat -b crash -d > "$tmp/crash"
if [[ "$ok" != true ]] || ! "$adb" shell pidof com.retrogbm >/dev/null || grep -Fq 'com.retrogbm' "$tmp/crash"; then
    cat "$tmp/crash" >&2
    echo "Launcher did not render the empty game library cleanly" >&2; exit 1
fi
echo "Passed Android 16 cold start: 16 KiB emulator, installed splits, visible empty library, no crash"
