#!/bin/sh
# fetch_raylib.sh: get raylib for the native viewer (native/viewer.c).
#
# Clones raylib at a pinned tag into build/_deps/raylib (once) and builds the
# static library with raylib's own Makefile. The root Makefile calls this when
# build/_deps/raylib/src/libraylib.a is missing; it is safe to run by hand.
#
# Linking needs the X11 and OpenGL development packages (on Ubuntu:
# libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
# libgl1-mesa-dev).
set -eu

RAYLIB_TAG=${RAYLIB_TAG:-6.2}
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEST="$ROOT/build/_deps/raylib"
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}

if [ ! -f "$DEST/src/raylib.h" ]; then
    echo "fetch_raylib: cloning raylib $RAYLIB_TAG into build/_deps/raylib"
    rm -rf "$DEST"
    mkdir -p "$(dirname "$DEST")"
    git clone --depth 1 --branch "$RAYLIB_TAG" https://github.com/raysan5/raylib "$DEST"
fi

if [ ! -f "$DEST/src/libraylib.a" ]; then
    echo "fetch_raylib: building libraylib.a (PLATFORM_DESKTOP, static)"
    make -C "$DEST/src" -j"$JOBS" PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC
fi

echo "fetch_raylib: $DEST/src/libraylib.a is ready"
