# PDFium (prebuilt)

Configure downloads the PDFium build pinned in buildspec.json (from
https://github.com/bblanchon/pdfium-binaries, BSD license) into .deps/ and
checks its SHA-256. To use a local copy instead, set -DPDFIUM_ROOT=<dir> with
include/, lib/ and bin/ inside.
