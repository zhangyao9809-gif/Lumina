#!/usr/bin/env bash
# Builds release/Lumina.exe + portable zip. Works on Linux (mingw-w64 cross compiler) and on
# Windows in Git Bash / MSYS2 with any GCC 13+ mingw-w64 toolchain (e.g. WinLibs) on PATH.
#   bash build.sh          release build
#   bash build.sh test     release/LuminaTest.exe with --selftest / --render-ui / --bench-* switches
set -euo pipefail
cd "$(dirname "$0")"

OUT="${OUT:-release}"
BUILD=build
PREFIX=""
if command -v x86_64-w64-mingw32-g++-posix >/dev/null; then CXX=x86_64-w64-mingw32-g++-posix; PREFIX=x86_64-w64-mingw32-
elif [[ "$(uname -s)" == Linux ]]; then CXX=x86_64-w64-mingw32-g++; PREFIX=x86_64-w64-mingw32-
else CXX=g++; fi

NAME=Lumina
DEFS=(-DNDEBUG)
if [[ "${1:-}" == test ]]; then NAME=LuminaTest; DEFS=(-DLUMINA_TEST); BUILD=build/test; fi
mkdir -p "$BUILD" "$OUT"

"${PREFIX}windres" -i res/app.rc -o "$BUILD/app.res" -O coff --codepage=65001

# Some toolchains inject their own manifest, which clashes with app.manifest: shadow it with an empty object
echo | "$CXX" -x c -c - -o "$BUILD/default-manifest.o"

CXXFLAGS=(-std=c++20 -D_UNICODE -DUNICODE "${DEFS[@]}" -Wall -Wextra -Wno-unused-parameter
          -Wno-missing-field-initializers -ffunction-sections -fdata-sections -fno-rtti -fmerge-all-constants)
OBJS=()
PIDS=()
for src in src/*.cpp; do
  base="$(basename "${src%.cpp}")"
  # Pixel loops need speed; UI code is optimised for size
  case "$base" in recorder|capture|util|scroll) opt=-O2 ;; *) opt=-Os ;; esac
  echo "[CXX] $base.cpp ($opt)"
  "$CXX" "${CXXFLAGS[@]}" $opt -c "$src" -o "$BUILD/$base.o" & PIDS+=($!)
  OBJS+=("$BUILD/$base.o")
done
for p in "${PIDS[@]}"; do wait "$p"; done

echo "[LD]  $NAME.exe"
"$CXX" -B"$BUILD/" -mwindows -municode -static -Wl,--gc-sections -Wl,-s "${OBJS[@]}" "$BUILD/app.res" -o "$OUT/$NAME.exe" \
  -lgdiplus -lole32 -loleaut32 -luuid -lwindowscodecs -ldwmapi -lshcore -lshell32 -lcomctl32 -lcomdlg32 \
  -limm32 -lpropsys -lksuser -lgdi32 -luser32 -ladvapi32
ls -l "$OUT/$NAME.exe"

if [[ "$NAME" == Lumina ]]; then
  PY=python3; command -v python3 >/dev/null && python3 -c '' 2>/dev/null || PY=python
  "$PY" -c 'import sys,zipfile; zipfile.ZipFile(sys.argv[1],"w",zipfile.ZIP_DEFLATED,compresslevel=9).write(sys.argv[2],"Lumina.exe")' \
    "$OUT/Lumina-win64-portable.zip" "$OUT/Lumina.exe"
  (cd "$OUT" && sha256sum Lumina.exe Lumina-win64-portable.zip)
fi
