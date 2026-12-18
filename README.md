# Photo REALLY Importer

Geometry Dash Geode mod that imports PNG/JPG/BMP images as editable level objects.

## Features
- Adds an **Import Image** button to the editor.
- Opens the native Geode file picker.
- Samples the image onto a compact grid (maximum 22 cells on the long side).
- Quantizes colors and merges horizontal runs into stretched block objects.
- Caps the import at 350 objects to keep levels lightweight.

Target: Geometry Dash 2.2091 + Geode 6.1.0.

## Build
With a configured Geode SDK, run `geode build`. GitHub Actions builds supported targets and uploads artifacts.
