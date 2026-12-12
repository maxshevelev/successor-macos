#!/bin/zsh
# Builds dist/SUCCESSOR.app: universal launcher + USB helper, shim DLL, patched wow64cpu.
# Neither SUCCESSOR nor Wine is bundled: on first run the launcher asks for SUCCESSOR and downloads Wine.
set -e
HERE="${0:A:h}"; cd "$HERE"
ROOT="${HERE:h}"
APP="dist/SUCCESSOR.app"

# 1. universal static libusb (once)
LIBUSB_SHA256=fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf
if [ ! -f third_party/libusb-universal/lib/libusb-1.0.a ]; then
  mkdir -p third_party && cd third_party
  curl -fsSL -o libusb.tar.bz2 https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.tar.bz2
  echo "$LIBUSB_SHA256  libusb.tar.bz2" | shasum -a 256 -c - >/dev/null || { echo "libusb download checksum mismatch"; exit 1; }
  tar xjf libusb.tar.bz2 && cd libusb-1.0.30
  # ac_cv_func_pipe2=no: the SDK has pipe2 but macOS < 26 does not; a weak NULL pipe2 crashed libusb_init on macOS 15
  ./configure --disable-dependency-tracking --enable-static --disable-shared --prefix="$PWD/../libusb-universal" \
    ac_cv_func_pipe2=no CFLAGS="-O2 -arch x86_64 -arch arm64 -mmacosx-version-min=11.0" >/dev/null
  make -j8 >/dev/null && make install >/dev/null
  cd ../..
fi

# 2. components
"$ROOT/helper/build.sh"
"$ROOT/shim/build.sh" >/dev/null
"$ROOT/wine-patches/wow64cpu/build.sh" >/dev/null

# guard: anything weak-imported may be missing on older macOS (that is how pipe2 crashed the helper)
WEAK=$(dyld_info -imports "$ROOT/helper/successor-usbd" | grep 'weak-import' || true)
[ -z "$WEAK" ] || { echo "helper has weak imports (would crash on older macOS):"; echo "$WEAK"; exit 1; }

# 3. launcher binary (universal)
mkdir -p build
for a in arm64 x86_64; do
  swiftc -O -target $a-apple-macos11.0 Sources/*.swift -o build/SuccessorLauncher-$a
done
lipo -create build/SuccessorLauncher-arm64 build/SuccessorLauncher-x86_64 -output build/SuccessorLauncher

# own icon, shown until the launcher can use the one from SUCCESSOR.exe
rm -rf build/AppIcon.iconset
swiftc Resources/make-icon.swift -o build/make-icon && build/make-icon build/AppIcon.iconset
iconutil -c icns build/AppIcon.iconset -o build/AppIcon.icns

# 4. bundle
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/payload"
cp Resources/Info.plist "$APP/Contents/"
cp build/AppIcon.icns "$APP/Contents/Resources/"
cp build/SuccessorLauncher "$ROOT/helper/successor-usbd" "$APP/Contents/MacOS/"
cp "$ROOT/shim/wdapi1400_32.dll" "$ROOT/wine-patches/wow64cpu/wow64cpu.dll" "$APP/Contents/Resources/payload/"
cp "$ROOT"/fonts/SuccessorMono-*.ttf "$ROOT/fonts/OFL.txt" "$APP/Contents/Resources/payload/"
# guard: SUCCESSOR is never distributed with the app, the user supplies it on first run
[ -z "$(find "$APP" -iname 'successor*.exe')" ] || { echo "bundle contains SUCCESSOR, it must not"; exit 1; }
# SIGN_IDENTITY: a "Developer ID Application" certificate (set by release.sh); without it the signature is ad hoc
if [ -n "$SIGN_IDENTITY" ]; then SIGN=(--options runtime --timestamp -s "$SIGN_IDENTITY"); else SIGN=(-s -); fi
codesign --force "${SIGN[@]}" -i local.successor-launcher.usbd "$APP/Contents/MacOS/successor-usbd"
codesign --force "${SIGN[@]}" "$APP"
codesign --verify --deep --strict "$APP"
echo "built $(pwd)/$APP ($(du -sh "$APP" | cut -f1))"
