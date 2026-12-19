#!/usr/bin/env bash
# Rebuild podium + cross-platform dependencies entirely under ~/.local/share,
# because /tmp is periodically wiped on this WSL image.
set -euo pipefail

DEPS="$HOME/.local/share/podium-deps"
BUILD="$HOME/projects/Podium/build-wsl"
mkdir -p "$DEPS" "$BUILD"

# SDL2 (static) with the X11 backend.
if [ ! -f "$DEPS/sdl/lib/libSDL2.a" ]; then
  git clone --depth 1 --branch release-2.32.8 https://github.com/libsdl-org/SDL \
    "$DEPS/sdl-src" 2>/dev/null || true
  mkdir -p "$DEPS/xext/X11/extensions"
  cat > "$DEPS/xext/X11/extensions/Xext.h" <<'EOF'
#ifndef PODIUM_FAKE_XEXT_H
#define PODIUM_FAKE_XEXT_H
#include <X11/Xlib.h>
#endif
EOF
  cat > "$DEPS/xext/X11/extensions/XShm.h" <<'EOF'
#ifndef PODIUM_FAKE_XSHM_H
#define PODIUM_FAKE_XSHM_H
#include <X11/Xlib.h>
typedef struct { int shmid; char* shmaddr; Bool readOnly; int shmflag; } XShmSegmentInfo;
#endif
EOF
  cmake -S "$DEPS/sdl-src" -B "$DEPS/sdl-build" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$DEPS/sdl" -DSDL_X11=ON -DSDL_WAYLAND=OFF \
    -DSDL_SHARED=OFF -DSDL_STATIC=ON -DX_INCLUDEDIR="$DEPS/xext" >/dev/null
  cmake --build "$DEPS/sdl-build" -j4 >/dev/null
  cmake --install "$DEPS/sdl-build" >/dev/null
fi

# SDL2_ttf for the in-window text.
if [ ! -f "$DEPS/sdl/lib/libSDL2_ttf.a" ]; then
  git clone --depth 1 --branch release-2.24.0 https://github.com/libsdl-org/SDL_ttf \
    "$DEPS/sdl-ttf-src" 2>/dev/null || true
  cmake -S "$DEPS/sdl-ttf-src" -B "$DEPS/sdl-ttf-build" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$DEPS/sdl" -DCMAKE_PREFIX_PATH="$DEPS/sdl" \
    -DSDL2TTF_SAMPLES=OFF -DBUILD_SHARED_LIBS=OFF >/dev/null
  cmake --build "$DEPS/sdl-ttf-build" -j4 >/dev/null
  cmake --install "$DEPS/sdl-ttf-build" >/dev/null
fi

# Dynarmic JIT.
if [ ! -f "$DEPS/dynarmic/src/dynarmic/libdynarmic.a" ]; then
  git clone --depth 1 https://github.com/azahar-emu/dynarmic "$DEPS/dynarmic-src" 2>/dev/null || true
  git -C "$DEPS/dynarmic-src" submodule update --init --recursive >/dev/null
  cmake -S "$DEPS/dynarmic-src" -B "$DEPS/dynarmic" -DCMAKE_BUILD_TYPE=Release \
    -DDYNARMIC_FRONTENDS=A32 -DDYNARMIC_TESTS=OFF >/dev/null
  cmake --build "$DEPS/dynarmic" -j4 >/dev/null
fi

cmake -S "$HOME/projects/Podium" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$DEPS/sdl" \
  -DPODIUM_DYNAVMIC_DIR="$DEPS/dynarmic-src" \
  -DCMAKE_CXX_FLAGS="-O3 -march=native"
cmake --build "$BUILD" -j4

echo "Podium ready: $BUILD/podium"
echo "Run: cd $BUILD && ./podium --ipsw ~/iPod4,1_6.1.6_10B500_Restore.ipsw"
