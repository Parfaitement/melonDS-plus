#!/bin/bash
# Builds melonDS+ as a single self-contained .exe (static Qt 6).
# Run from an MSYS2 UCRT64 shell, with mingw-w64-ucrt-x86_64-qt6-static installed.
set -e
cd "$(dirname "$0")/.."

EXTRA="$(pkg-config --static --libs harfbuzz libtiff-4) -lws2_32 -lcrypt32 -lzstd"

cmake -B build-static -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON \
  -DCMAKE_PREFIX_PATH=/ucrt64/qt6-static -DCMAKE_CXX_STANDARD_LIBRARIES="$EXTRA"
cmake --build build-static -j "$(nproc)"

if objdump -p "build-static/melonDS+.exe" | grep 'DLL Name' | grep -qiE 'lib|qt|sdl|zlib'; then
  echo "warning: the executable depends on non-system DLLs"
else
  echo "OK: build-static/melonDS+.exe has no external DLL dependencies"
fi
