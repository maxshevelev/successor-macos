# SUCCESSOR for macOS

Runs the original Windows `SUCCESSOR.exe` (SUCCESSOR programmer, USB `2A2D:2019`) on macOS,
on both Apple Silicon and Intel, macOS 11+.

This is an unofficial project, not affiliated with the author of SUCCESSOR. SUCCESSOR itself is not included:
you need an installed copy (the folder with `SUCCESSOR.exe`, e.g. copied over from a Windows machine).
`SUCCESSOR.exe` is never modified and keeps updating itself.

## How it works

- SUCCESSOR runs under Wine (the [Gcenx](https://github.com/Gcenx/macOS_Wine_builds) build, Wine Devel 11.21).
- Jungo WinDriver's `wdapi1400_32.dll` is replaced with a shim that forwards USB requests to the native
  `successor-usbd` helper (libusb) over `127.0.0.1:47019`.
- File open/save dialogs are shown as native NSOpenPanel / NSSavePanel, via `127.0.0.1:47020`.
- Wine's `wow64cpu.dll` is patched: the 32→64 switch uses `push/retf` instead of `ljmp *mem`, which
  Rosetta 2 sometimes executes incorrectly (SUCCESSOR crashed at startup).
- `SUCCESSOR Launcher.app` is a menu-bar launcher: it prepares the environment, starts the helper and SUCCESSOR,
  and shows whether the programmer is connected.

## Building

Requires Xcode Command Line Tools and LLVM 22 from Homebrew (to build the Windows DLLs):

```sh
brew install llvm@22 lld@22
./launcher/build.sh
```

The script downloads Wine (~215 MB, SHA-256 verified), libusb and the Wine headers by itself.
Output: `launcher/dist/SUCCESSOR Launcher.app` (~850 MB including Wine). You can move it to `/Applications`.
The LLVM paths can be overridden with the `LLVM_BIN` and `LLD_LINK` environment variables.

## First run

1. The launcher asks where SUCCESSOR is installed (the folder with `SUCCESSOR.exe`).
   The folder is copied to `~/Library/Application Support/SUCCESSOR Launcher/SUCCESSOR/`; the original is left untouched.
   From then on SUCCESSOR runs and updates itself in that copy.
2. On Apple Silicon it offers to install Rosetta 2 if it is missing.
3. The Wine prefix is created (about a minute), then SUCCESSOR opens.

The app and menu-bar icons are taken from your `SUCCESSOR.exe`.
To pick a different SUCCESSOR folder, delete `~/Library/Application Support/SUCCESSOR Launcher/SUCCESSOR/`.

## Layout

| Directory | What |
|---|---|
| `launcher/` | The launcher (Swift, universal). `build.sh` builds the whole app |
| `helper/` | `successor-usbd`: USB helper on libusb (universal). `cfgtest.c`, `lsdesc.c` are debugging tools |
| `shim/` | `wdapi1400_32.dll`: replacement for Jungo WinDriver's DLL (i386 PE) with the same ordinals (13–21, 127, 141, 146) |
| `wine-patches/wow64cpu/` | Patched `wow64cpu.dll` for Wine 11.21 (`rosetta-retf.patch`) |

## Runtime data

- `~/Library/Application Support/SUCCESSOR Launcher/SUCCESSOR/`: working copy of SUCCESSOR (exe, logs, dumps, settings)
- `~/Library/Application Support/SUCCESSOR Launcher/prefix/`: Wine prefix
- `~/Library/Logs/SUCCESSOR Launcher/`: `setup.log`, `usbd.log`, `wine.log`; the shim writes `wdapi_shim.log` into the SUCCESSOR folder

## Gotchas

- Wine's own `lib/wine/x86_64-windows/wow64cpu.dll` must stay **original**, otherwise wineboot can't build
  the 32-bit side of the prefix. The patched one goes into `prefix/.../system32/` and is enabled with
  `WINEDLLOVERRIDES=wow64cpu=n` for SUCCESSOR only.
- On every start the launcher re-installs the shim and the patched wow64cpu if something replaced them;
  the originals are kept as `.jungo` / `.orig`.
- To upgrade Wine: change the version and SHA-256 in `launcher/build.sh` and the tag in `wine-patches/wow64cpu/build.sh`,
  rebuild the patch, and delete the prefix so it gets recreated.
- A build host on a newer SDK may weak-link symbols that older macOS versions lack (that is how `pipe2` in libusb
  crashed the helper on macOS 15). `build.sh` fails if the helper has any weak imports.

## License

MIT (see `LICENSE`), except `wine-patches/wow64cpu/cpu.c` and its patch, which are Wine code under LGPL 2.1+.
