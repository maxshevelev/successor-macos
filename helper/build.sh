#!/bin/zsh
# Builds successor-usbd (native macOS USB helper), universal x86_64+arm64, libusb linked statically.
set -e
HERE="${0:A:h}"; cd "$HERE"
U="${HERE:h}/launcher/third_party/libusb-universal"
[ -f "$U/lib/libusb-1.0.a" ] || { echo "build libusb first (launcher/build.sh)"; exit 1; }
clang -O2 -Wall -Wno-unused-parameter -arch x86_64 -arch arm64 -mmacosx-version-min=11.0 \
  -I"$U/include/libusb-1.0" successor-usbd.c "$U/lib/libusb-1.0.a" \
  -framework IOKit -framework CoreFoundation -framework Security -lpthread -o successor-usbd
echo "built $(pwd)/successor-usbd"
