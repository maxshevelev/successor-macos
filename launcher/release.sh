#!/bin/zsh
# Builds dist/SUCCESSOR-<version>.zip: signed with a Developer ID and notarized by Apple. Preparation: see README.
#   SIGN_IDENTITY   certificate, needed only if there are several "Developer ID Application" ones
#   NOTARY_PROFILE  keychain profile made by `notarytool store-credentials` (default: successor-notary)
set -e
HERE="${0:A:h}"; cd "$HERE"
APP="dist/SUCCESSOR.app"
PROFILE="${NOTARY_PROFILE:-successor-notary}"

if [ -z "$SIGN_IDENTITY" ]; then
  # hashes, as several certificates may have the same name
  FOUND=(${(f)"$(security find-identity -v -p codesigning | grep '"Developer ID Application' | grep -v REVOKED | awk '{print $2}')"})
  [ ${#FOUND} -eq 1 ] || { echo "${#FOUND} valid \"Developer ID Application\" certificates found, expected 1 (or set SIGN_IDENTITY)"; exit 1; }
  SIGN_IDENTITY="$FOUND[1]"
fi
export SIGN_IDENTITY
xcrun notarytool history --keychain-profile "$PROFILE" >/dev/null || { echo "no usable notarization login \"$PROFILE\", see README"; exit 1; }
if pgrep -f "$HERE/$APP/" >/dev/null; then echo "quit SUCCESSOR first"; exit 1; fi

./build.sh
VERSION=$(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' "$APP/Contents/Info.plist")
ZIP="dist/SUCCESSOR-$VERSION.zip"

ditto -c -k --keepParent "$APP" build/notarize.zip
RESULT=$(xcrun notarytool submit build/notarize.zip --keychain-profile "$PROFILE" --wait --output-format json)
ID=$(print -r -- "$RESULT" | plutil -extract id raw -)
STATUS=$(print -r -- "$RESULT" | plutil -extract status raw -)
if [ "$STATUS" != Accepted ]; then
  echo "notarization: $STATUS"
  xcrun notarytool log "$ID" --keychain-profile "$PROFILE"
  exit 1
fi

xcrun stapler staple "$APP"
xcrun stapler validate "$APP"
spctl --assess --type execute -v "$APP"
rm -f "$ZIP"
ditto -c -k --keepParent "$APP" "$ZIP"   # again, now with the ticket
echo "built $HERE/$ZIP"
shasum -a 256 "$ZIP"
