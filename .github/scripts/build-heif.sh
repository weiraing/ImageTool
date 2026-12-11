#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR/../.."

VER_HEIF=1.23.7
VER_DE265=1.1.3
QT_ROOT="${QT_ROOT_DIR:-}"
TOOLS_ROOT="${IQTA_TOOLS:-}"
if [ -z "$TOOLS_ROOT" ] && [ -n "$QT_ROOT" ]; then
    root="${QT_ROOT//\\//}"
    TOOLS_ROOT="$(dirname "$(dirname "$root")")/Tools"
fi
if [ -z "$TOOLS_ROOT" ]; then
    echo "IQTA_TOOLS (or QT_ROOT_DIR) is required" >&2
    exit 1
fi

MINGW_BIN="$TOOLS_ROOT/mingw1310_64/bin"
if [ -d "$MINGW_BIN" ]; then
    export PATH="$(cygpath -u "$MINGW_BIN" 2>/dev/null || echo "$MINGW_BIN"):$PATH"
fi
GCC=gcc
GXX=g++
NINJA="$(command -v ninja || true)"
if [ -z "$NINJA" ]; then
    NINJA="$TOOLS_ROOT/Ninja/ninja.exe"
fi
if [ ! -f "$NINJA" ]; then
    echo "ninja not found" >&2
    exit 1
fi
DIST="$(cygpath -m "$PWD")/third_party/heif-dist"

mkdir -p third_party/_dl

fetch() {
    if [ -s "$2" ]; then
        echo "cached: $2"
        return 0
    fi
    echo "fetch: $1"
    if ! curl -fsSL --http1.1 --retry 5 --retry-all-errors --retry-delay 2 --max-time 300 -o "$2" "$1"; then
        rm -f "$2"
        return 1
    fi
}

fetch_gh() {
    fetch "https://github.com/$1/archive/refs/tags/$2.tar.gz" "$3" \
        || fetch "https://codeload.github.com/$1/tar.gz/refs/tags/$2" "$3"
}

fetch_gh "strukturag/libheif" "v$VER_HEIF" "third_party/_dl/libheif-$VER_HEIF.tar.gz"
fetch_gh "strukturag/libde265" "v$VER_DE265" "third_party/_dl/libde265-$VER_DE265.tar.gz"

mkdir -p third_party/libheif third_party/libde265
[ -f third_party/libheif/CMakeLists.txt ] \
    || tar xzf "third_party/_dl/libheif-$VER_HEIF.tar.gz" -C third_party/libheif --strip-components=1
[ -f third_party/libde265/CMakeLists.txt ] \
    || tar xzf "third_party/_dl/libde265-$VER_DE265.tar.gz" -C third_party/libde265 --strip-components=1

cmake -S third_party/libde265 -B third_party/_build-de265 -G Ninja \
    -DCMAKE_MAKE_PROGRAM="$NINJA" -DCMAKE_C_COMPILER="$GCC" -DCMAKE_CXX_COMPILER="$GXX" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DENABLE_SDL=OFF -DENABLE_ENCODER=OFF -DENABLE_SHERLOCK265=OFF \
    -DENABLE_INTERNAL_DEVELOPMENT_TOOLS=OFF -DWITH_FUZZERS=OFF \
    -DCMAKE_INSTALL_PREFIX="$DIST"
cmake --build third_party/_build-de265 --target install

cmake -S third_party/libheif -B third_party/_build-heif -G Ninja \
    -DCMAKE_MAKE_PROGRAM="$NINJA" -DCMAKE_C_COMPILER="$GCC" -DCMAKE_CXX_COMPILER="$GXX" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DENABLE_PLUGIN_LOADING=OFF \
    -DCMAKE_C_FLAGS="-DLIBDE265_STATIC_BUILD" -DCMAKE_CXX_FLAGS="-DLIBDE265_STATIC_BUILD" \
    -DWITH_LIBDE265=ON -DWITH_LIBDE265_PLUGIN=OFF \
    -DWITH_X265=OFF -DWITH_KVAZAAR=OFF -DWITH_UVG266=OFF -DWITH_VVDEC=OFF -DWITH_VVENC=OFF \
    -DWITH_X264=OFF -DWITH_OpenH264_DECODER=OFF -DWITH_DAV1D=OFF \
    -DWITH_AOM_DECODER=OFF -DWITH_AOM_ENCODER=OFF -DWITH_SvtEnc=OFF -DWITH_RAV1E=OFF \
    -DWITH_JPEG_DECODER=OFF -DWITH_JPEG_ENCODER=OFF \
    -DWITH_OPENJPEG_ENCODER=OFF -DWITH_OPENJPEG_DECODER=OFF -DWITH_FFMPEG_DECODER=OFF \
    -DWITH_OPENJPH_ENCODER=OFF -DWITH_OPENJPH_DECODER=OFF \
    -DWITH_LIBSHARPYUV=OFF -DWITH_UNCOMPRESSED_CODEC=OFF \
    -DWITH_EXAMPLES=OFF -DWITH_EXAMPLE_HEIF_THUMB=OFF -DWITH_EXAMPLE_HEIF_VIEW=OFF \
    -DWITH_GDK_PIXBUF=OFF -DBUILD_TESTING=OFF \
    -DCMAKE_PREFIX_PATH="$DIST" -DCMAKE_INSTALL_PREFIX="$DIST"
cmake --build third_party/_build-heif --target install

echo "heif-dist ready"
