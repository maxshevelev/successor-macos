#!/bin/zsh
# Builds the patched wow64cpu.dll (Wine 11.21). If ../../prefix exists (dev setup), installs it there too.
# Fix: Rosetta 2 sometimes stays in 32-bit mode after the indirect far jmp (ff 2d) used for the
# 32->64 switch; using push cs64 / push target / retf instead avoids it.
set -e
HERE="${0:A:h}"; cd "$HERE"
ROOT="${HERE:h:h}"
BREW=/opt/homebrew; [ -d $BREW/opt/llvm@22 ] || BREW=/usr/local   # Apple Silicon, Intel
L=${LLVM_BIN:-$BREW/opt/llvm@22/bin}
LLD=${LLD_LINK:-$BREW/opt/lld@22/bin/lld-link}
INC=include
# SHA-256 of the uncompressed tar: GitLab generates the archive on request, so the gzip bytes may change
INC_TAR_SHA256=7db893967b85b255254bd0e60b83f4874ec1e149f3a239568ec32f1523ac3d42
if [ ! -d $INC ]; then
  curl -fsSL -o inc.tgz 'https://gitlab.winehq.org/wine/wine/-/archive/wine-11.21/wine-wine-11.21.tar.gz?path=include'
  [ "$(gunzip -c inc.tgz | shasum -a 256 | cut -d' ' -f1)" = "$INC_TAR_SHA256" ] || { echo "Wine headers checksum mismatch"; exit 1; }
  tar xzf inc.tgz && mv wine-wine-11.21-include/include . && rm -rf wine-wine-11.21-include inc.tgz
fi
$L/llvm-dlltool -m i386:x86-64 -d ntdll.def -l libntdll.a
$L/llvm-dlltool -m i386:x86-64 -d wow64.def -l libwow64.a
$L/clang -target x86_64-pc-windows-gnu -O2 -nostdinc -isystem $($L/clang -print-resource-dir)/include \
  -I$INC/msvcrt -I$INC -D__WINESRC__ -D__WINE_PE_BUILD -D_WIN64 -D_MSVCR_VER=0 -DWINE_NO_TRACE_MSGS \
  -fno-stack-protector -ffreestanding -fms-extensions -fno-builtin -Wno-ignored-attributes -Wno-pragma-pack \
  -c cpu.c -o cpu.o
$LLD /dll /machine:x64 /nodefaultlib /entry:DllMain /base:0x7a400000 /dynamicbase /def:wow64cpu.def \
  /out:wow64cpu.dll cpu.o libntdll.a libwow64.a
printf 'Wine builtin DLL' | dd of=wow64cpu.dll bs=1 seek=64 conv=notrunc 2>/dev/null
# Only into a prefix (never into Wine's lib dir: wineboot breaks). Run apps with WINEDLLOVERRIDES=wow64cpu=n.
for d in "$ROOT/prefix/drive_c/windows/system32"; do
  [ -d "$d" ] || continue
  [ -f "$d/wow64cpu.dll.orig" ] || cp "$d/wow64cpu.dll" "$d/wow64cpu.dll.orig"
  cp wow64cpu.dll "$d/wow64cpu.dll" && echo "installed -> $d"
done
