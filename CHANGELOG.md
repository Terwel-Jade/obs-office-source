# Changelog

## 0.3.0 (2026-12-20)

First tagged release. Windows and macOS.

### Highlights since 0.2.0
- **macOS PowerPoint now loads decks.** PowerPoint for Mac is driven in short,
  separate steps: the private copy opens through Launch Services, the
  presentation is addressed by its exact file name, PDF export is tried first,
  and slide pictures are the fallback. Leftover copies are closed first, and
  every step has a time limit with a clear error naming the step that stalled.
- **Loading window.** A non-modal "Loading <file>" window shows progress while
  Office converts a file.
- **Password to modify.** Decks protected only against editing now open
  read-only on both platforms, the same as clicking "Read Only". Encrypted
  files still ask for your own password.
- **All slides window.** The active slide has a bold orange frame.
- **Document Control dock** stays in place across OBS restarts.

### Requirements
- OBS Studio 30.0 or newer (built against 31.1).
- Microsoft 365 or Office 2021 for .pptx, .docx and .xlsx. PDF needs nothing
  extra.

### Known limits
- The macOS package is unsigned, so macOS asks you to allow it in
  System Settings > Privacy & Security the first time.
