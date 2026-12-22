# Office & PDF Source for OBS

Show PowerPoint, Word, Excel and PDF files directly in an OBS Studio scene, and
control them without leaving OBS. No window capture, and no slideshow window to
keep open on screen.

![A PowerPoint deck in an OBS scene, with the Document Control dock on the right](docs/images/obs-overview.png)

**[Download the latest release](https://github.com/Terwel-Jade/obs-office-source/releases/latest)**
for Windows or macOS · [What's new](CHANGELOG.md)

## What it does

- **Slides as a normal OBS source.** Resize it, crop it and layer it like any other source.
- **A control dock** with the current and next slide side by side.
- **Slide transitions**: cut, fade or fade to black, for the whole deck or slide by slide.
- **Scrolling documents.** PDF, Word and Excel files scroll and zoom like a PDF viewer.
- **Embedded video and audio** in `.pptx` files, with their own Audio Mixer channel.
- **Text overlays** that you can add live, without editing the file.
- **Hotkeys** for moving, scrolling, zooming, media and overlays.
- **Automatic reload** when you save the file in Office.

Your original files are never changed. Office opens a private copy instead.

## What you need

| | |
|---|---|
| OBS Studio | 30.0 or newer |
| System | Windows (64-bit) or macOS |
| PowerPoint, Word and Excel files | Microsoft 365 or Office 2021, installed on the same computer |
| PDF files | Nothing extra |

## Install

Close OBS, then download the file for your system from the
[latest release](https://github.com/Terwel-Jade/obs-office-source/releases/latest):

- **Windows:** run the file ending in `windows-x64-Installer.exe`.
- **macOS:** open the file ending in `macos-universal.pkg`. The package is
  unsigned, so macOS asks you to allow it in **System Settings > Privacy &
  Security**. The first time you load an Office file, also allow OBS to control
  the Office app.

## Quick start

**1. Add the source.** In the Sources panel, click **+** and choose
**Office / PDF Document**. Pick your file next to **Document**.

<img src="docs/images/source-properties.png" width="560" alt="Source properties with the document, size, render mode and sizing settings">

**2. Wait for the first load.** Office converts the file once, which can take a
minute. After that, the file opens from a cache until you change it.

<img src="docs/images/loading-window.png" width="340" alt="Loading window showing Microsoft Word converting a file">

**3. Open the dock.** Choose **Docks > Document Control**, then use
**Previous** and **Next** to present.

To try it without your own files, use the samples in [`docs/demo`](docs/demo).

## The Document Control dock

<img src="docs/images/control-dock.png" width="361" alt="Document Control dock with current and next slide previews and navigation buttons">

| Control | What it does |
|---|---|
| Drop-down at the top | Chooses which document you are controlling |
| **\|<** and **>\|** | Go to the first or last slide |
| **Previous** / **Next** | Move one slide. The mouse wheel over the preview does the same |
| **Into this slide** | Sets the transition and its length for the current slide |
| **All slides...** | Opens thumbnails of the whole deck |
| **Text overlays...** | Adds text on top of the document |
| **Hide overlays** | Hides or shows all overlays at once |

Buttons for scrolling and zooming, or for playing media, appear when the
document has something to scroll or play. The dock works even when the source is
not in the scene you are showing.

### Jump to any slide

**All slides...** shows every slide, with an orange frame around the current one.
Double-click a slide to go to it.

![All slides window with six thumbnails and the current slide framed in orange](docs/images/all-slides.png)

### Add text on the fly

Overlays appear on one page or on all of them. They are saved with your scene
collection, never in the document.

<img src="docs/images/text-overlays.png" width="600" alt="Text overlays window with text, font, size, colour and position settings">

## Scrolling documents

PDF, Word and Excel files open as one long page. Scroll with the dock buttons,
the mouse wheel over the dock preview, or hotkeys. You can also right-click the
source, choose **Interact**, and use the mouse wheel or arrow keys.

![A Word document scrolled in OBS, with scroll and zoom buttons in the dock](docs/images/scroll-mode.png)

To show one page at a time instead, set **Render mode** to **Paged** in the
source properties.

## Hotkeys

Set these in **Settings > Hotkeys**. Each source has its own set:

- Next, previous, first and last slide or page
- Scroll up and down, zoom in and out
- Play/pause and restart slide media
- Show or hide text overlays

## Good to know

- **Animations are not played.** Each slide is shown as a finished picture.
- **Video and audio** work in `.pptx` files, not in the older `.ppt` format. To
  hear them on your own speakers, open **Advanced Audio Properties** and set
  Audio Monitoring to **Monitor and Output**.
- **Password-protected files** ask for the file's password. It is kept in memory
  only and never saved. PowerPoint for Mac can't open these from OBS, so use an
  unprotected copy there.
- **Cached conversions** stay on your computer, in
  `%LOCALAPPDATA%\obs-office-source\cache` on Windows and
  `~/Library/Caches/obs-office-source` on macOS. Password-protected files are
  not cached.

Found a problem? [Open an issue](https://github.com/Terwel-Jade/obs-office-source/issues)
and include your OBS log (**Help > Log Files**).

## Build from source

The first configure downloads OBS sources and dependencies (several hundred MB).

**Windows** needs Visual Studio 2022 or 2026 with Desktop development with C++,
CMake 3.28+ and Git. In a Developer PowerShell for VS:

```powershell
# Visual Studio 2022
cmake --preset windows-x64
cmake --build --preset windows-x64

# Visual Studio 2026
cmake --preset windows-x64-vs2026
cmake --build --preset windows-x64-vs2026
```

Run `scripts\check-toolchain.ps1` to check your setup. To test the build, copy
`obs-office-source.dll` and `pdfium.dll` from `build_x64\RelWithDebInfo` to
`C:\ProgramData\obs-studio\plugins\obs-office-source\bin\64bit`, and the contents
of `data` to `C:\ProgramData\obs-studio\plugins\obs-office-source\data`.

**macOS** needs Xcode 15+ and CMake 3.28+:

```sh
cmake --preset macos
cmake --build --preset macos
```

GitHub Actions builds both platforms on every push to `main`.

## License

GPL-2.0-or-later, see [LICENSE](LICENSE). PDFium, which draws the pages, is
BSD-licensed.
