#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
REL="/home/antigravity/release"
BUILD="$ROOT/build"

mkdir -p "$BUILD" "$REL"

python3 "$ROOT/res/gen_icon.py"
x86_64-w64-mingw32-windres -i "$ROOT/res/app.rc" -o "$BUILD/app.res" -O coff --codepage=65001

CXXFLAGS=(
  -std=c++20 -O2 -DNDEBUG
  -Wall -Wextra -Wno-unused-parameter
  -D_UNICODE -DUNICODE
  -ffunction-sections -fdata-sections
)

OBJS=()
for src in "$ROOT"/src/*.cpp; do
  base="$(basename "${src%.cpp}")"
  obj="$BUILD/${base}.o"
  echo "[CXX] $base.cpp"
  x86_64-w64-mingw32-g++-posix "${CXXFLAGS[@]}" -c "$src" -o "$obj"
  OBJS+=("$obj")
done

echo "[LD]  Lumina.exe"
x86_64-w64-mingw32-g++-posix \
  -mwindows -municode \
  -static -static-libgcc -static-libstdc++ \
  -Wl,--gc-sections -Wl,-s \
  "${OBJS[@]}" "$BUILD/app.res" \
  -o "$REL/Lumina.exe" \
  -lgdiplus -lole32 -loleaut32 -luuid -lwindowscodecs \
  -ldwmapi -lshcore -lshell32 -lcomctl32 -lcomdlg32 -limm32 \
  -lpropsys -lksuser -lgdi32 -luser32 -ladvapi32

x86_64-w64-mingw32-strip "$REL/Lumina.exe"

(
  cd "$REL"
  rm -f "拾屏.exe" "拾屏-win64-portable.zip" "Lumina-win64-portable.zip"
  zip -q -9 "Lumina-win64-portable.zip" "Lumina.exe"
)

echo "=== Built Artifacts ==="
ls -lh "$REL/Lumina.exe" "$REL/Lumina-win64-portable.zip"
sha256sum "$REL/Lumina.exe" "$REL/Lumina-win64-portable.zip"
