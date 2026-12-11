#!/bin/zsh
# Builds dist/SUCCESSOR Launcher.app: universal launcher + USB helper, bundled Wine, shim DLL, patched wow64cpu.
# SUCCESSOR itself is not bundled: on first run the launcher asks where it is installed.
set -e
HERE="${0:A:h}"; cd "$HERE"
ROOT="${HERE:h}"
APP="dist/SUCCESSOR Launcher.app"

# 0. Wine (Gcenx macOS build), downloaded once into vendor/
WINE_VER=11.21
WINE_TXZ="wine-devel-$WINE_VER-macos-x64.tar.xz"
WINE_SHA256=9909b486657e10ab66c7279371ae1f990345b596b3b1b3a0cf21f28af24fa0ce
WINE_SRC="$ROOT/vendor/Wine Devel.app/Contents/Resources/wine"
if [ ! -x "$WINE_SRC/bin/wine" ]; then
  mkdir -p "$ROOT/vendor/dl"
  [ -f "$ROOT/vendor/dl/$WINE_TXZ" ] || curl -fL -o "$ROOT/vendor/dl/$WINE_TXZ" \
    "https://github.com/Gcenx/macOS_Wine_builds/releases/download/$WINE_VER/$WINE_TXZ"
  echo "$WINE_SHA256  $ROOT/vendor/dl/$WINE_TXZ" | shasum -a 256 -c - >/dev/null || { echo "Wine download checksum mismatch"; exit 1; }
  tar xJf "$ROOT/vendor/dl/$WINE_TXZ" -C "$ROOT/vendor"
fi

# 1. universal static libusb (once)
if [ ! -f third_party/libusb-universal/lib/libusb-1.0.a ]; then
  mkdir -p third_party && cd third_party
  curl -fsSL -o libusb.tar.bz2 https://github.com/libusb/libusb/releases/download/v1.0.30/libusb-1.0.30.tar.bz2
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

# 5. bundle
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/payload"
cp Resources/Info.plist "$APP/Contents/"
cp build/SuccessorLauncher "$ROOT/helper/successor-usbd" "$APP/Contents/MacOS/"
cp "$ROOT/shim/wdapi1400_32.dll" "$ROOT/wine-patches/wow64cpu/wow64cpu.dll" "$APP/Contents/Resources/payload/"
ditto "$WINE_SRC" "$APP/Contents/Resources/wine"
# Wine's own lib dir must keep the ORIGINAL wow64cpu (wineboot fails to build the 32-bit side with ours);
# the launcher puts the patched one into the prefix after wineboot.
W64="$APP/Contents/Resources/wine/lib/wine/x86_64-windows"
if [ -f "$W64/wow64cpu.dll.orig" ]; then mv -f "$W64/wow64cpu.dll.orig" "$W64/wow64cpu.dll"; fi
cmp -s "$W64/wow64cpu.dll" "$ROOT/wine-patches/wow64cpu/wow64cpu.dll" && { echo "bundled wine has patched wow64cpu, need the original"; exit 1; }
codesign --force -s - "$APP/Contents/MacOS/successor-usbd" "$APP/Contents/MacOS/SuccessorLauncher"
echo "built $(pwd)/$APP ($(du -sh "$APP" | cut -f1))"
