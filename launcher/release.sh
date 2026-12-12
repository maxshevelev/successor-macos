#!/bin/zsh
# Builds dist/SUCCESSOR-<version>.dmg: signed with a Developer ID and notarized by Apple. Preparation: see README.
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
DMG="dist/SUCCESSOR-$VERSION.dmg"

notarize() {   # <file to send>
  local result id state
  result=$(xcrun notarytool submit "$1" --keychain-profile "$PROFILE" --wait --output-format json)
  id=$(print -r -- "$result" | plutil -extract id raw -)
  state=$(print -r -- "$result" | plutil -extract status raw -)
  [ "$state" = Accepted ] && return
  echo "notarization of $1: $state"
  xcrun notarytool log "$id" --keychain-profile "$PROFILE"
  exit 1
}

# The app gets its own ticket, so that it also opens offline after it was copied out of the disk image.
ditto -c -k --keepParent "$APP" build/notarize.zip
notarize build/notarize.zip
xcrun stapler staple -q "$APP"
spctl --assess --type execute -v "$APP"

# disk image: the app and a link to Applications to drag it to
rm -rf build/dmg "$DMG"
mkdir -p build/dmg
ditto "$APP" build/dmg/SUCCESSOR.app
ln -s /Applications build/dmg/Applications
hdiutil create -quiet -volname SUCCESSOR -srcfolder build/dmg -fs HFS+ -format UDZO "$DMG"
codesign --timestamp -s "$SIGN_IDENTITY" "$DMG"
notarize "$DMG"
xcrun stapler staple -q "$DMG"
spctl --assess --type open --context context:primary-signature -v "$DMG"
echo "built $HERE/$DMG"
shasum -a 256 "$DMG"
