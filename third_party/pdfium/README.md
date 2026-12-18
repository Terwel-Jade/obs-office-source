# PDFium (prebuilt)

The PDF backend links a prebuilt PDFium. Put it here so the folder looks like:

```
third_party/pdfium/include/fpdfview.h ...
third_party/pdfium/lib/pdfium.dll.lib   (Windows)   or  lib/libpdfium.dylib (macOS)
third_party/pdfium/bin/pdfium.dll       (Windows)
```

Recommended source: the BSD-licensed builds at
https://github.com/bblanchon/pdfium-binaries/releases (pdfium-win-x64.tgz,
pdfium-mac-univ.tgz). Then configure with `-DENABLE_PDFIUM=ON`.

Phase P1 will automate the download and pin a version and hash in buildspec.json.
