#!/bin/sh
# Core tests, then the real plug-in code in a stand-in host (needs mingw-w64 and wine).
set -e
cd "$(dirname "$0")/.."
B=${BUILD_DIR:-/tmp/mooncloud-filter-test}; mkdir -p "$B"
CXX=x86_64-w64-mingw32-g++-posix
F="-std=c++17 -O2 -Wall -Wextra -Wno-multichar -Wno-cast-function-type -Icore -Isrc -Itest/sdk_stub -static"
g++ -std=c++17 -O2 -Wall -Wextra -Icore test/core_test.cpp -o "$B/core_test" & 
$CXX $F -shared src/plugin.cpp src/ui_win.cpp -o "$B/MooncloudEquirect.8bf" -lgdi32 -lcomctl32 & P=$!
$CXX $F test/fake_host.cpp -o "$B/fake_host.exe" & Q=$!
wait $P; wait $Q; wait
"$B/core_test"
[ "$1" = build ] || (cd "$B" && env -i HOME="$HOME" PATH=/usr/bin:/bin:/usr/lib/wine DISPLAY="$DISPLAY" WINEDEBUG=-all timeout 300 wine fake_host.exe)
