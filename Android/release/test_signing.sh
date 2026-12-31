#!/usr/bin/env bash
# CI self-test of the actual signing command using a throwaway key (the output is discarded).
set -euo pipefail
bundle=${1:?Pass the unsigned AAB}
root=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export ANDROID_UPLOAD_KEYSTORE="$tmp/throwaway.p12" ANDROID_UPLOAD_KEY_ALIAS=test-only
export ANDROID_UPLOAD_STORE_PASSWORD=test-only ANDROID_UPLOAD_KEY_PASSWORD=test-only
keytool -genkeypair -noprompt -storetype PKCS12 -keystore "$ANDROID_UPLOAD_KEYSTORE" \
    -alias "$ANDROID_UPLOAD_KEY_ALIAS" -storepass:env ANDROID_UPLOAD_STORE_PASSWORD \
    -keypass:env ANDROID_UPLOAD_KEY_PASSWORD -keyalg RSA -keysize 2048 -validity 730 \
    -dname 'CN=Disposable Signing Test'
ANDROID_UPLOAD_CERT_SHA256=$(keytool -exportcert -keystore "$ANDROID_UPLOAD_KEYSTORE" \
    -alias "$ANDROID_UPLOAD_KEY_ALIAS" -storepass:env ANDROID_UPLOAD_STORE_PASSWORD | sha256sum | cut -d' ' -f1)
export ANDROID_UPLOAD_CERT_SHA256
"$root/sign_bundle.sh" "$bundle" "$tmp/signed.aab"
if ANDROID_UPLOAD_CERT_SHA256=$(printf '0%.0s' {1..64}) "$root/sign_bundle.sh" "$bundle" "$tmp/bad.aab"; then
    echo "Signing unexpectedly accepted an incorrect certificate" >&2; exit 1
fi
if "$root/sign_bundle.sh" "$tmp/signed.aab" "$tmp/again.aab"; then
    echo "Signing unexpectedly accepted an already signed bundle" >&2; exit 1
fi
echo "Verified signing, pinned-certificate rejection, and re-signing rejection"
