#!/usr/bin/env bash
# Check the SAME unsigned AAB that will be signed, not merely the standalone APK.
# Signing below is only for locally generated test APK splits, never the AAB.
set -euo pipefail
: "${ANDROID_HOME:?Set ANDROID_HOME to the Android SDK}"
: "${BUNDLETOOL_JAR:?Set BUNDLETOOL_JAR to a verified bundletool-all JAR}"
aab=${1:?Usage: verify_bundle.sh app-release.aab}
root=$(cd "$(dirname "$0")" && pwd)
tools="$ANDROID_HOME/build-tools/35.0.0"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
set_path=${2:-"$tmp/set.apks"} # optional output for a follow-up device test; contains only disposable signatures
bt=(java -jar "$BUNDLETOOL_JAR")
"${bt[@]}" validate --bundle="$aab"
"${bt[@]}" dump manifest --bundle="$aab" > "$tmp/manifest.xml"
python3 - "$tmp/manifest.xml" <<'PY'
import sys, xml.etree.ElementTree as ET
m = ET.parse(sys.argv[1]).getroot()
a = "{http://schemas.android.com/apk/res/android}"
s = m.find("uses-sdk")
if (m.get("package") != "com.retrogbm" or s is None or s.get(a+"minSdkVersion") != "29" or
        int(s.get(a+"targetSdkVersion", "0")) < 36 or m.find("application").get(a+"debuggable","false") != "false"):
    raise SystemExit("release manifest has unexpected app ID, SDK levels or debuggability")
print(f"Verified {m.get('package')} v{m.get(a+'versionName')} ({m.get(a+'versionCode')}); target {s.get(a+'targetSdkVersion')}")
PY
"${bt[@]}" dump config --bundle="$aab" > "$tmp/config"
grep -q 'PAGE_ALIGNMENT_16K' "$tmp/config" || { echo "AAB does not request 16 KiB ZIP alignment" >&2; exit 1; }
python3 "$root/verify_native.py" "$aab"
keytool -genkeypair -noprompt -storetype PKCS12 -keystore "$tmp/test.p12" -alias ci-only \
    -storepass test-only -keypass test-only -keyalg RSA -keysize 2048 -validity 2 \
    -dname 'CN=Disposable Split Validation'
"${bt[@]}" build-apks --bundle="$aab" --output="$set_path" --ks="$tmp/test.p12" \
    --ks-key-alias=ci-only --ks-pass=pass:test-only --key-pass=pass:test-only
unzip -qq "$set_path" '*.apk' -d "$tmp/apks"
count=0
while IFS= read -r -d '' apk; do
    "$tools/zipalign" -c -P 16 4 "$apk" >/dev/null
    count=$((count + 1))
done < <(find "$tmp/apks" -type f -name '*.apk' -print0)
if (( count == 0 )); then echo "bundletool generated no APKs" >&2; exit 1; fi
echo "Verified 16 KiB zip alignment of $count bundle-generated APKs (not installed or uploaded)"
