# Office & PDF Source for OBS

A native OBS Studio source that shows PowerPoint (.pptx), Word (.docx), Excel
(.xlsx) and PDF files in a scene, rendered offscreen into a texture (never
window capture), with hotkeys, a control dock and plugin-side transitions.

Windows and macOS only. Office files are rendered by the installed Microsoft
Office apps (COM on Windows, Apple events on macOS). PDFs use a bundled PDFium.

## Status: Office + PDF rendering on Windows (phase P2)

What works in this build:

- **PowerPoint, Word and Excel files render for real on Windows.** The
  installed Office app opens a private temp copy of the file read-only,
  hidden, with macros disabled, and exports a PDF to `%TEMP%\obs-office-source`.
  PDFium then draws those pages. The original file is never opened for
  writing, and a PowerPoint the user already has open is never closed.
- **PDF files** render through the bundled PDFium (downloaded and checked by
  SHA-256 during configure, shipped as `pdfium.dll` next to the plugin).
- The **Office / PDF Document** source: file picker, width/height, render
  mode, sizing (fit/stretch/full/fill), transition (cut/fade/fade-to-black)
  with duration in ms, "apply to all slides", previous/next/reload.
- Hotkeys per source: next, previous, first, last (Settings > Hotkeys).
- **Document Control** dock (Docks menu) with current + next previews and
  navigation, working even when the source is not on Program/Preview.
- Popup when the needed Office app is not installed.
- Auto-reload when the file changes on disk (debounced).

- **Scroll mode** (default for PDF/Word/Excel via "Auto"): pages stacked like a
  browser PDF viewer, smooth scrolling, zoom 25-400%. Scroll with the mouse
  wheel or arrow/Page/Home/End keys in OBS's Interact window (right-click the
  source > Interact), the dock's scroll and zoom buttons or the mouse wheel
  over the dock preview, or the Scroll/Zoom hotkeys.
- **Export cache**: Office exports are kept in
  `%LOCALAPPDATA%\obs-office-source\cache` (newest 30) and reused until the
  file changes, so reopening is instant. Files opened with a password are
  never cached.

- **Embedded media** (.pptx, paged mode): videos and sounds inserted in the
  deck are extracted (miniz) and played by OBS's own media source, drawn at
  the shape's place on the slide. Sound comes out on the source's own Audio Mixer channel (volume, mute, monitoring); one media item per slide carries sound at a time.
  Media starts when its slide appears (turn off "Play embedded video/audio" to
  start it yourself) and stops when you leave the slide. Play/Pause and
  Restart are in the dock and as hotkeys.
- **Per-slide transitions**: the dock's "Into this slide" row sets Cut/Fade/
  Fade to black and the duration for the current slide; "Default" follows the
  source setting. Stored in the OBS source settings, never in the file.

- **Password-protected files**: OBS asks for the file's own password (masked)
  and opens it with standard Office/PDFium decryption. The password stays in
  memory only (for auto-reload) and is never saved. No cracking or bypass.
- **Instant reload**: on Windows the file's folder is watched with native
  change notifications, so a save in Office reloads the source within about a
  second. Network folders that can't be watched fall back to a quick check.
- **Text overlays** (dock > Text overlays...): light text boxes drawn over
  the document, with font, size, bold/italic/underline, text colour, optional
  background box, position, and "all pages" or one page. Saved with the scene
  collection only, never in the file. "Hide overlays" in the dock or the
  Show/hide hotkey toggles them live.

- **All slides window** (dock > All slides...): a separate window with
  numbered thumbnails of every slide/page, like a slide sorter. Click to
  select, double-click or Enter to go there; the slide on air is highlighted.

- **macOS** (first build, not yet tested on a Mac): Office files are exported
  by the installed PowerPoint/Word/Excel for Mac through Apple events and
  rendered with the bundled PDFium (libpdfium.dylib inside the .plugin).
  The app works on a private copy in the shared Office folder
  (~/Library/Group Containers/UBF8T346G9.Office/obs-office-source), so the
  original is never touched. The first time, macOS asks to let OBS control
  each Office app (System Settings > Privacy & Security > Automation); if
  that permission is refused, the source shows how to turn it back on.
  The Office app may briefly show the document while it exports. Exports are
  cached in ~/Library/Caches/obs-office-source. Password-protected Word and
  Excel files work; PowerPoint for Mac can't take a password from automation,
  so use an unprotected copy of a protected deck. Exports with fonts that
  can't be embedded have no picture fallback on Mac yet.

Not yet: media in legacy .ppt files.

## Roadmap

| Phase | Scope |
|---|---|
| P0 | Scaffold, source type, render pipeline, dock (done) |
| P1 | PDF via PDFium, paged + browser-like scroll and zoom (done) |
| P2 | Windows Office backend via COM + PDF export, picture fallback, cache (done) |
| P3 | Embedded video/audio with its own mixer channel, per-slide transitions in the dock (done) |
| P4 | Native file watchers, light text/format overlays, own-password prompt, All slides window (done) |
| P5 | macOS Office backend (Apple events) + bundled PDFium; built by GitHub Actions (in progress) |

Password-protected files: the plugin asks for **your own** password and
opens the file with standard decryption. It never uses password-cracking or
bypass services. Files are never written to.

## Building on Windows

Needs Visual Studio 2022 or 2026 (Desktop development with C++, Windows SDK
10.0.22621), CMake 3.28+ and Git. Check with:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\check-toolchain.ps1
```

Then, from this folder in a **Developer PowerShell for VS** (so cmake is on PATH):

```powershell
# Visual Studio 2026 (v18):
cmake --preset windows-x64-vs2026
cmake --build --preset windows-x64-vs2026

# Visual Studio 2022 (v17), also what CI uses:
cmake --preset windows-x64
cmake --build --preset windows-x64
```

The first configure downloads the OBS sources and prebuilt dependencies
listed in `buildspec.json` (several hundred MB) and builds libobs, so it takes
a while. The plugin ends up in `build_x64\RelWithDebInfo\obs-office-source.dll`.

To test, copy into your OBS install (or use `cmake --install build_x64 --prefix <dir>`):

```
C:\ProgramData\obs-studio\plugins\obs-office-source\bin\64bit\obs-office-source.dll  (+ pdfium.dll)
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
