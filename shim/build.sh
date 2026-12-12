#!/bin/zsh
# Builds the wdapi1400_32.dll shim (i386 PE). If ../app holds a SUCCESSOR folder (dev setup), installs it there too.
set -e
HERE="${0:A:h}"; cd "$HERE"
BREW=/opt/homebrew; [ -d $BREW/opt/llvm@22 ] || BREW=/usr/local   # Apple Silicon, Intel
L=${LLVM_BIN:-$BREW/opt/llvm@22/bin}
LLD=${LLD_LINK:-$BREW/opt/lld@22/bin/lld-link}
$L/llvm-dlltool -m i386 -k -d kernel32.def -l libkernel32.a
$L/llvm-dlltool -m i386 -k -d ws2_32.def -l libws2_32.a
$L/llvm-dlltool -m i386 -k -d user32.def -l libuser32.a
$L/clang -target i686-pc-windows-msvc -O2 -ffreestanding -fno-builtin -fno-stack-protector -Wall -Wno-unused-parameter -c wdapi_shim.c -o wdapi_shim.o
$LLD /dll /machine:x86 /nodefaultlib /entry:DllMain@12 /def:wdapi1400_32.def /out:wdapi1400_32.dll wdapi_shim.o libkernel32.a libws2_32.a libuser32.a
APP=../app
[ -f $APP/SUCCESSOR.exe ] || exit 0
[ -f $APP/wdapi1400_32.dll.jungo ] || cp $APP/wdapi1400_32.dll $APP/wdapi1400_32.dll.jungo
cp wdapi1400_32.dll $APP/wdapi1400_32.dll && echo "installed -> $APP/wdapi1400_32.dll"
