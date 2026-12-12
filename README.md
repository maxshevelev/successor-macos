# SUCCESSOR for macOS

Runs the original Windows `SUCCESSOR.exe` (SUCCESSOR programmer from Sergey Vertyanov, USB `2A2D:2019`) on macOS,
on both Apple Silicon and Intel, macOS 11+.

This is an unofficial project, not affiliated with the author of SUCCESSOR. SUCCESSOR itself is not included:
on first launch the app downloads it from its developer's website or takes a copy you already have.
`SUCCESSOR.exe` is never modified and keeps updating itself.

<img width="1190" height="810" alt="image" src="https://github.com/user-attachments/assets/7a716ca5-67e0-410f-9d2d-1e363a991913" />


## How it works

- SUCCESSOR runs under Wine (the [Gcenx](https://github.com/Gcenx/macOS_Wine_builds) build, Wine Devel 11.21).
  It is not part of the app: the launcher downloads exactly that version on first launch and verifies its SHA-256.
- Jungo WinDriver's `wdapi1400_32.dll` is replaced with a shim that forwards USB requests to the native
  `successor-usbd` helper (libusb) over `127.0.0.1:47019`.
- File open/save dialogs are shown as native NSOpenPanel / NSSavePanel, via `127.0.0.1:47020`.
- SUCCESSOR's interface uses Consolas, which macOS lacks and which can't be redistributed. The launcher puts
  a stand-in with the same metrics into the prefix: Successor Menlo, made on the spot from the system's Menlo, or the
  bundled Successor Mono (`defaults write local.successor-launcher Font mono`; `defaults delete` the key to go back).
  If Consolas itself is installed on the Mac, Wine uses that.
- The shim corrects Wine's RichEdit (seen in the HEX view): an unrequested scroll bar, a wrong visible row count, unwanted scrolling and wrong character widths after resizing the window; it also speeds up filling and wheel-scrolling that view (`shim/richedit.c`).
- On Retina displays Wine runs at 192 DPI in physical pixels, so text is sharp; windows and
  fonts that SUCCESSOR doesn't scale itself are enlarged (`shim/retina.c`; off:
  `defaults write local.successor-launcher Retina -bool NO`).
- While the main window changes its size, painting is off until the end, and one-coloured theme backgrounds are filled
  instead of stretched; otherwise resizing is slow, above all on Retina displays (`shim/resize.c`).
  While the edge is dragged, SUCCESSOR gets the new size only when the mouse pauses or is released.
- "Apply settings" in the motherboard window hides that window instead of minimizing it to the Dock; choosing the chip
  again shows it with everything entered (`shim/hidewindow.c`).
- The Dock shows SUCCESSOR's icon in the rounded macOS shape: the launcher draws it, the shim hands it to Wine instead of
  the square one from the exe (`shim/dockicon.c`).
- Cmd+Q closes SUCCESSOR like the red button, Cmd+H hides it (`shim/mackeys.c`; hiding is done by the launcher).
- SUCCESSOR's update window starts minimized; the shim keeps it hidden instead, so it does not fly into the Dock.
- Wine's `wow64cpu.dll` is patched: the 32→64 switch uses `push/retf` instead of `ljmp *mem`, which
  Rosetta 2 sometimes executes incorrectly (SUCCESSOR crashed at startup).
- `SUCCESSOR.app` is a menu-bar launcher: it prepares the environment, starts the helper and SUCCESSOR,
  and shows whether the programmer is connected.

## Building

Requires Xcode Command Line Tools and LLVM 22 from Homebrew (to build the Windows DLLs):

```sh
brew install llvm@22 lld@22
./launcher/build.sh
```

The script downloads libusb and the Wine headers by itself and verifies their SHA-256.
Output: `launcher/dist/SUCCESSOR.app` (a few MB; neither SUCCESSOR nor Wine is inside). You can move it to `/Applications`.
The LLVM paths can be overridden with the `LLVM_BIN` and `LLD_LINK` environment variables.

### Signed release

`./launcher/release.sh` builds the app, signs it with a Developer ID, has Apple notarize it and makes
`launcher/dist/SUCCESSOR-<version>.dmg`. Once before that:

1. Create a "Developer ID Application" certificate: Xcode → Settings → Accounts → Manage Certificates → +.
2. Store the notarization login in the keychain (it asks for an app-specific password from account.apple.com):
   `xcrun notarytool store-credentials successor-notary --apple-id <Apple ID> --team-id <team ID>`

A signed app keeps its own icon in Finder, because changing it would break the signature; the Dock shows SUCCESSOR's.

## First run

1. The launcher offers to download the original SUCCESSOR from its developer's website (`www.vssh.store`, about 9 MB).
   You can also choose a copy you already have: the distribution archive (`.rar`, also `.zip`/`.7z`), the folder unpacked
   from it, or an existing installation (`SUCCESSOR.exe` may be up to two folders deeper).
   It is unpacked or copied to `~/Library/Application Support/SUCCESSOR Launcher/SUCCESSOR/`; the original is left untouched.
   From then on SUCCESSOR runs and updates itself in that copy.
2. On Apple Silicon it offers to install Rosetta 2 if it is missing.
3. Wine is downloaded (about 226 MB, about 600 MB on disk without Mono and Gecko, which are not needed).
   Without an internet connection, get `wine-devel-11.21-macos-x64.tar.xz` from the Gcenx releases elsewhere and choose the file.
4. The Wine prefix is created (about a minute), then SUCCESSOR opens.

The app and menu-bar icons are taken from your `SUCCESSOR.exe`; until then the app shows its own icon (`launcher/Resources/make-icon.swift`).
To pick a different SUCCESSOR folder, delete `~/Library/Application Support/SUCCESSOR Launcher/SUCCESSOR/`.

## Layout

| Directory | What |
|---|---|
| `launcher/` | The launcher (Swift, universal). `build.sh` builds the whole app |
| `helper/` | `successor-usbd`: USB helper on libusb (universal). `cfgtest.c`, `lsdesc.c` are debugging tools |
| `shim/` | `wdapi1400_32.dll`: replacement for Jungo WinDriver's DLL (i386 PE) with the same ordinals (13–21, 127, 141, 146) |
| `fonts/` | Successor Mono: stand-in for Consolas with the same metrics, made from Noto Sans Mono by `make-font.py` |
| `wine-patches/wow64cpu/` | Patched `wow64cpu.dll` for Wine 11.21 (`rosetta-retf.patch`) |

## Runtime data

- `~/Library/Application Support/SUCCESSOR Launcher/SUCCESSOR/`: working copy of SUCCESSOR (exe, logs, dumps, settings)
- `~/Library/Application Support/SUCCESSOR Launcher/wine-11.21/`: Wine
- `~/Library/Application Support/SUCCESSOR Launcher/prefix/`: Wine prefix
- `~/Library/Logs/SUCCESSOR Launcher/`: `setup.log`, `usbd.log`, `wine.log`; the shim writes `wdapi_shim.log` into the SUCCESSOR folder

## Gotchas

- Wine's own `lib/wine/x86_64-windows/wow64cpu.dll` must stay **original**, otherwise wineboot can't build
  the 32-bit side of the prefix. The patched one goes into `prefix/.../system32/` and is enabled with
  `WINEDLLOVERRIDES=wow64cpu=n` for SUCCESSOR only.
- On every start the launcher re-installs the shim and the patched wow64cpu if something replaced them;
  the originals are kept as `.jungo` / `.orig`.
- To upgrade Wine: change the version and SHA-256 in `launcher/Sources/WineRuntime.swift` and the tag and header SHA-256 in `wine-patches/wow64cpu/build.sh`,
  rebuild the patch, and delete the prefix so it gets recreated.
- A build host on a newer SDK may weak-link symbols that older macOS versions lack (that is how `pipe2` in libusb
  crashed the helper on macOS 15). `build.sh` fails if the helper has any weak imports.

## License

MIT (see `LICENSE`), except `wine-patches/wow64cpu/cpu.c` and its patch, which are Wine code under LGPL 2.1+,
and `fonts/*.ttf`, which are derived from Noto Sans Mono under the SIL Open Font License 1.1 (`fonts/OFL.txt`).
