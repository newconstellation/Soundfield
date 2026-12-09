#!/usr/bin/env bash
# Signs SF2's Mac bundles with a Developer ID certificate and notarizes them with Apple, so macOS
# opens them without the "unidentified developer" block. CI runs this only when the secrets exist:
#   MACOS_CERT_P12        Developer ID Application certificate + key, exported as .p12, base64-encoded
#   MACOS_CERT_PASSWORD   the password chosen when exporting the .p12
#   APPLE_ID              the Apple Account email of the developer account
#   APPLE_APP_PASSWORD    an app-specific password for that account (account.apple.com)
#   APPLE_TEAM_ID         the 10-character Team ID (developer.apple.com > Membership)
# Usage: sign-macos.sh <artefacts dir>   e.g. build/plugin/SF2_artefacts/Release
set -euo pipefail

ART="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"
BUNDLES=("$ART/Standalone/SF2.app" "$ART/VST3/SF2.vst3")
[ -d "$ART/AU/SF2.component" ] && BUNDLES+=("$ART/AU/SF2.component")

# A throwaway keychain holding only the certificate, unlocked for codesign.
KEYCHAIN="$RUNNER_TEMP/sf2-signing.keychain-db"
KEYCHAIN_PASSWORD="$(uuidgen)"
echo "$MACOS_CERT_P12" | base64 --decode > "$RUNNER_TEMP/cert.p12"
security create-keychain -p "$KEYCHAIN_PASSWORD" "$KEYCHAIN"
trap 'security delete-keychain "$KEYCHAIN" 2>/dev/null || true; rm -f "$RUNNER_TEMP/cert.p12"' EXIT
security set-keychain-settings -lut 21600 "$KEYCHAIN"
security unlock-keychain -p "$KEYCHAIN_PASSWORD" "$KEYCHAIN"
security import "$RUNNER_TEMP/cert.p12" -k "$KEYCHAIN" -P "$MACOS_CERT_PASSWORD" -T /usr/bin/codesign
security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "$KEYCHAIN_PASSWORD" "$KEYCHAIN" > /dev/null
security list-keychains -d user -s "$KEYCHAIN" $(security list-keychains -d user | tr -d '"')
rm -f "$RUNNER_TEMP/cert.p12"

IDENTITY="$(security find-identity -v -p codesigning "$KEYCHAIN" | sed -n 's/.*"\(Developer ID Application:[^"]*\)".*/\1/p' | head -n 1)"
if [ -z "$IDENTITY" ]; then
    echo "::error::No 'Developer ID Application' certificate in MACOS_CERT_P12"
    exit 1
fi
echo "Signing as: $IDENTITY"

# Hardened runtime is required for notarization. The app also needs the audio-input entitlement,
# or the hardened runtime gives it a silent microphone.
for b in "${BUNDLES[@]}"; do
    ENT=()
    [[ "$b" == *.app ]] && ENT=(--entitlements "$HERE/SF2.entitlements")
    codesign --force --timestamp --options runtime "${ENT[@]}" --sign "$IDENTITY" "$b"
    codesign --verify --strict --verbose=2 "$b"
done

# One submission for all three bundles, then staple each so they open offline too.
SUBMIT="$RUNNER_TEMP/sf2-notarize.zip"
rm -rf "$RUNNER_TEMP/notarize" && mkdir -p "$RUNNER_TEMP/notarize"
for b in "${BUNDLES[@]}"; do cp -R "$b" "$RUNNER_TEMP/notarize/"; done
(cd "$RUNNER_TEMP" && ditto -c -k --keepParent notarize "$SUBMIT")

xcrun notarytool submit "$SUBMIT" --apple-id "$APPLE_ID" --password "$APPLE_APP_PASSWORD" \
    --team-id "$APPLE_TEAM_ID" --wait --timeout 30m --output-format json | tee "$RUNNER_TEMP/notary.json"
if ! grep -q '"status" *: *"Accepted"' "$RUNNER_TEMP/notary.json"; then
    ID="$(sed -n 's/.*"id" *: *"\([^"]*\)".*/\1/p' "$RUNNER_TEMP/notary.json" | head -n 1)"
    [ -n "$ID" ] && xcrun notarytool log "$ID" --apple-id "$APPLE_ID" --password "$APPLE_APP_PASSWORD" --team-id "$APPLE_TEAM_ID" || true
    echo "::error::Apple did not accept the notarization"
    exit 1
fi

for b in "${BUNDLES[@]}"; do
    xcrun stapler staple "$b"
done
spctl --assess --type execute --verbose "$ART/Standalone/SF2.app"

