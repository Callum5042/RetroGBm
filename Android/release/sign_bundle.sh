#!/usr/bin/env bash
# Offline signing of a verified unsigned AAB. Never prints passwords or modifies the input.
set -euo pipefail
: "${ANDROID_UPLOAD_KEYSTORE:?Set ANDROID_UPLOAD_KEYSTORE to the absolute keystore path}"
: "${ANDROID_UPLOAD_STORE_PASSWORD:?Missing store password}"
: "${ANDROID_UPLOAD_KEY_ALIAS:?Missing key alias}"
: "${ANDROID_UPLOAD_KEY_PASSWORD:?Missing key password}"
: "${ANDROID_UPLOAD_CERT_SHA256:?Set expected upload certificate SHA-256 (not the Play app signing certificate)}"
input=${1:?Usage: sign_bundle.sh unsigned.aab output.aab}
output=${2:?Usage: sign_bundle.sh unsigned.aab output.aab}
[[ -f "$input" && ! -e "$output" ]] || { echo "Missing input or output already exists" >&2; exit 1; }
expected=$(printf '%s' "$ANDROID_UPLOAD_CERT_SHA256" | tr -d ':[:space:]' | tr '[:lower:]' '[:upper:]')
[[ "$expected" =~ ^[0-9A-F]{64}$ ]] || { echo "Invalid upload certificate fingerprint" >&2; exit 1; }
tmp=$(mktemp -d "$(dirname "$output")/.play-sign.XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
ks=(-keystore "$ANDROID_UPLOAD_KEYSTORE" -storepass:env ANDROID_UPLOAD_STORE_PASSWORD)
keytool -exportcert "${ks[@]}" -alias "$ANDROID_UPLOAD_KEY_ALIAS" -file "$tmp/upload.der" >/dev/null
actual=$(openssl dgst -sha256 -r "$tmp/upload.der" | cut -d' ' -f1 | tr '[:lower:]' '[:upper:]')
[[ "$actual" == "$expected" ]] || { echo "Upload-key fingerprint mismatch" >&2; exit 1; }
if openssl x509 -inform der -in "$tmp/upload.der" -noout -subject -nameopt RFC2253 | grep -iq 'CN=Android Debug'; then
    echo "Refusing Android Debug certificate" >&2; exit 1
fi
# Refuse already signed AABs, rather than making a bundle with multiple signers.
unzip -Z1 "$input" > "$tmp/entries"
if grep -Eiq '^META-INF/([^/]+\.(SF|RSA|DSA|EC)|SIG-[^/]+)$' "$tmp/entries"; then
    echo "Input AAB already contains a signature" >&2; exit 1
fi
jarsigner "${ks[@]}" -keypass:env ANDROID_UPLOAD_KEY_PASSWORD \
    -signedjar "$tmp/upload.aab" "$input" "$ANDROID_UPLOAD_KEY_ALIAS"
# Trust the explicit upload keystore, not the OS root CAs. Also require the expected alias.
jarsigner -verify -strict "${ks[@]}" "$tmp/upload.aab" "$ANDROID_UPLOAD_KEY_ALIAS"
mv "$tmp/upload.aab" "$output"
echo "Verified upload AAB signed by certificate SHA-256 $actual"
