# Equirectangular Transform (Photoshop filter)

Native filter, **Filter > Mooncloud > Equirectangular Transform...**, that rotates an
equirectangular layer in yaw, pitch and roll. It is written to work as a smart filter on a
smart object. 8, 16 and 32 bits, RGB and grayscale.

Status: Windows only. Built against Adobe's 2027 SDK and tested in a stand-in host
(`test/fake_host.cpp`), not yet in Photoshop.

## Install
Copy `MooncloudEquirect.8bf` to `C:\Program Files\Common Files\Adobe\Plug-Ins\CC\` and restart Photoshop.

## Build
Needs the Photoshop Plug-in SDK, 2027 or later, from Adobe's developer console. Keep it out of this repository.
- Windows: Visual Studio with "Desktop development with C++", then `build_windows.bat "C:\path\to\sdk"`. Not tried yet.
- Linux: `PHOTOSHOP_SDK=/path/to/sdk test/run.sh` cross-builds with mingw-w64 and runs the tests under Wine.
  The current .8bf comes from this route.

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
- `src/plugin.cpp`: Photoshop entry point. `src/ui_win.cpp`: dialog.
- `src/PiPLs.json`: how Photoshop finds the filter (the 2027 SDK replaced .r files with this).
  `src/plugin.rc` embeds it. Setting keys must match `src/terminology.h`.
