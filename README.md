# Office & PDF Source for OBS

A native OBS Studio source that shows PowerPoint (.pptx), Word (.docx), Excel
(.xlsx) and PDF files in a scene, rendered offscreen into a texture (never
window capture), with hotkeys, a control dock and plugin-side transitions.

Windows and macOS only. Office files are rendered by the installed Microsoft
Office apps (COM on Windows, Apple events on macOS). PDFs use a bundled PDFium.

## Status: scaffold (phase P0)

What works in this build:

- The **Office / PDF Document** source type: file picker, width/height,
  render mode (paged/scroll), sizing (fit/stretch/full/fill), transition
  (cut/fade/fade-to-black) with duration in ms, "apply to all slides", and
  previous/next/reload buttons.
- Hotkeys per source: next, previous, first, last (Settings > Hotkeys).
- Worker thread that opens documents and renders pages into a cache; the
  graphics thread uploads them as textures and composites transitions.
- **Document Control** dock (Docks menu) with current + next previews and
  navigation. It works even when the source is not on Program/Preview.
- Popup when the needed Office app is not installed (checked through the
  app's COM registration on Windows, its bundle id on macOS).
- Auto-reload when the file changes on disk (debounced).
- PDF backend via PDFium, built when `-DENABLE_PDFIUM=ON`.

Until the Office backends land, Office files show **numbered placeholder
pages** so the whole pipeline can be tested.

## Roadmap

| Phase | Scope |
|---|---|
| P0 | Scaffold, source type, render pipeline, dock (this build) |
| P1 | PDF via PDFium (browser-like scroll + zoom), PDFium download in buildspec |
| P2 | Windows Office backend (COM, read-only open, offscreen page export) |
| P3 | Embedded video/audio, per-slide transitions UI in the dock |
| P4 | Native file watchers, light text/format overlays, own-password prompt |
| P5 | macOS Office backend (ScriptingBridge) |

Password-protected files: the plugin asks for **your own** password and
opens the file with standard decryption. It never uses password-cracking or
bypass services. Files are never written to.

## Building on Windows

Needs Visual Studio 2022 or 2026 (Desktop development with C++, Windows SDK
10.0.22621), CMake 3.28+ (Visual Studio ships one) and Git. Run the commands
below from a Developer PowerShell for Visual Studio. Check with:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\check-toolchain.ps1
```

Then, from this folder, with Visual Studio 2022:

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64
```

or with Visual Studio 2026 (this preset silences warning C4244 in OBS's own
sources, which the newer compiler flags):

```powershell
cmake --preset windows-x64-vs2026
cmake --build --preset windows-x64-vs2026
```

The first configure downloads the OBS sources and prebuilt dependencies
listed in `buildspec.json` (several hundred MB) and builds libobs, so it takes
a while. The plugin ends up in `build_x64\RelWithDebInfo\obs-office-source.dll`.

To test, copy into your OBS install (or use `cmake --install build_x64 --prefix <dir>`):

```
C:\ProgramData\obs-studio\plugins\obs-office-source\bin\64bit\obs-office-source.dll
C:\ProgramData\obs-studio\plugins\obs-office-source\data\  (contents of .\data)
```

## Building on macOS

Needs Xcode 15+ and CMake 3.28+:

```sh
cmake --preset macos
cmake --build --preset macos
```

The GitHub Actions workflows in `ci/github` (rename to `.github`, see
`ci/README.md`) build both platforms when the
project is pushed to GitHub, which is the easiest way to get a macOS build
from a Windows machine.

## Supported versions

Built against OBS Studio 31.1 (see `buildspec.json`). The dock uses
`obs_frontend_add_dock_by_id`, so OBS 30.0 or newer is required. Office 2021
or Microsoft 365 is expected for the Office backends.

## Layout

```
src/plugin-main.cpp            module entry, dock creation
src/office-source.*            the OBS source (threads, textures, transitions)
src/document/                  backends: placeholder, office-win (COM), office-mac, pdf (PDFium)
src/render/                    sizing/layout and transition maths
src/ui/                        control dock, popups
src/util/file-watcher.*        debounced auto-reload
data/                          locale strings and the page-fade shader
cmake/, ci/github/              from the official obs-plugintemplate
```

License: GPL-2.0-or-later (see LICENSE). PDFium is BSD-licensed.
