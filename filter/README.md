# Equirectangular Transform (Photoshop filter)

Native filter, **Filter > Mooncloud > Equirectangular Transform...**, that rotates an
equirectangular layer in yaw, pitch and roll. It is written to work as a smart filter on a
smart object. 8, 16 and 32 bits, RGB and grayscale.

Status: Windows source only. It has run against a stand-in host (`test/fake_host.cpp`), not yet
against Adobe's SDK or in Photoshop.

## Build (Windows)
1. Install Visual Studio (or its Build Tools) with "Desktop development with C++".
2. Download the **Photoshop Plug-in and Connection SDK** from Adobe's developer console (Adobe ID needed).
3. `build_windows.bat "C:\path\to\sdk"` writes `build\MooncloudEquirect.8bf`.
4. Copy it to `C:\Program Files\Common Files\Adobe\Plug-Ins\CC\` and restart Photoshop.

## Use
- The layer is read against the **canvas**, so the canvas must be the panorama: 2:1, or taller, in
  which case the top 2:1 is transformed and the rest is left alone.
- "Sky only" is for half equirects (horizon on the bottom edge). Pitch and roll then bring in empty
  areas: transparent on layers with transparency, black otherwise.
- "Smooth" is bilinear. "Sharp" is bicubic clamped to its neighbours, so suns do not ring.
- The whole layer is held in memory: 16 bytes per pixel, 512 MB for an 8192x4096 RGBA layer.
- 8 and 16-bit pixels are filtered as stored (not linearised).

## Code
- `core/equirect_transform.h`: maths, no Photoshop dependency.
- `src/plugin.cpp`: Photoshop entry point. `src/ui_win.cpp`: dialog. `src/plugin.r`: PiPL.
- `test/run.sh`: tests on Linux with mingw-w64 and Wine. `test/sdk_stub` is a hand-written
  stand-in for Adobe's headers; never ship a build made with it.
