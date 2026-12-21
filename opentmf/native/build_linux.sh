#!/bin/bash
# Builds the native part of tmvs-look for Linux x64 and runs both tests (CMakeLists.txt here, g++ and Ninja).
#   ./build_linux.sh                 in WSL or on Linux
#   TMVS_WORK=<dir>                  sources are copied there and built there (default /home/horizon-linuxcheck/tmvs-menu)
#   HORIZON_HOST=<dir>               the horizon-host export (default /mnt/g/Coding/_build/tmvs-menu/hh)
#   TMVS_REPO=<dir>                  the repo (default: two folders up from this script)
#   TMVS_OUT=<dir>                   where libtmvs-look.so goes (default /mnt/g/Coding/_build/tmvs-menu/linux)
# The copy keeps the Windows drives out of the compile (faster, no CRLF trouble with the tools).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="${TMVS_REPO:-$(cd "$HERE/../.." && pwd)}"
W="${TMVS_WORK:-/home/horizon-linuxcheck/tmvs-menu}"
HH="${HORIZON_HOST:-/mnt/g/Coding/_build/tmvs-menu/hh}"
OUT="${TMVS_OUT:-/mnt/g/Coding/_build/tmvs-menu/linux}"
mkdir -p "$W/repo/opentmf" "$W/hh/sdk" "$OUT"
rm -rf "$W/repo/opentmf/native" "$W/repo/opentmf/tmvs-look" "$W/repo/thumbnails"
cp -r "$REPO/opentmf/native" "$REPO/opentmf/tmvs-look" "$W/repo/opentmf/"
cp -r "$REPO/thumbnails" "$W/repo/"
rm -rf "$W/hh/include" "$W/hh/ui-core" "$W/hh/sdk/opentmf" "$W/hh/third_party"
mkdir -p "$W/hh/third_party" "$W/hh/sdk/opentmf"
cp -r "$HH/include" "$HH/ui-core" "$W/hh/"
cp "$HH/sdk/opentmf/horizon_on_opentmf.h" "$W/hh/sdk/opentmf/"
cp -r "$HH/third_party/imgui" "$HH/third_party/stb" "$W/hh/third_party/"
cmake -S "$W/repo/opentmf/native" -B "$W/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ \
      -DHORIZON_HOST="$W/hh"
cmake --build "$W/build"
ctest --test-dir "$W/build" --output-on-failure
cp "$W/build/out/libtmvs-look.so" "$OUT/"
echo "built $OUT/libtmvs-look.so"
