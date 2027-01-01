#!/bin/sh
# Cross-builds the plug-in on Linux and runs it in a stand-in host.
#   PHOTOSHOP_SDK=/path/to/sdk test/run.sh [build]
# Needs g++, mingw-w64 (posix threads) and wine. "build" skips the host run.
set -e
cd "$(dirname "$0")/.."
API="${PHOTOSHOP_SDK:?set PHOTOSHOP_SDK to the unpacked Adobe SDK}/pluginsdk/photoshopapi"
B=${BUILD_DIR:-/tmp/mooncloud-filter-test}; mkdir -p "$B"
T=x86_64-w64-mingw32
# WIN32=1 matters: Adobe's headers use it to choose the struct packing.
F="-std=c++17 -O2 -Wall -Wextra -Wno-multichar -Wno-cast-function-type -D_M_X64=100 -DWIN32=1 -D_WINDOWS -DNOMINMAX
 -Icore -Isrc -isystem $API -isystem $API/photoshop -isystem $API/pica_sp -static -s"
$T-windres -Isrc -O coff src/plugin.rc "$B/plugin.res"
g++ -std=c++17 -O2 -Wall -Wextra -Icore test/core_test.cpp -o "$B/core_test" & P=$!
$T-g++-posix $F -shared src/plugin.cpp src/ui_win.cpp "$B/plugin.res" -o "$B/MooncloudEquirect.8bf" -lgdi32 -lcomctl32 & Q=$!
$T-g++-posix $F test/fake_host.cpp -o "$B/fake_host.exe" & R=$!
wait $P; wait $Q; wait $R
"$B/core_test"
[ "$1" = build ] || (cd "$B" && env -i HOME="$HOME" PATH=/usr/bin:/bin DISPLAY="$DISPLAY" WINEDEBUG=-all timeout 300 wine fake_host.exe)
