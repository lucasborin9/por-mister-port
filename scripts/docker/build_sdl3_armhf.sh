#!/usr/bin/env bash
# Cross-build SDL3 for MiSTer (armhf) inside the build container.
# MiSTer has no X11/Wayland: video is written straight to the FPGA framebuffer by our
# frontend, so SDL only needs ALSA audio, joystick/gamepad, and dummy/offscreen video.
# Run inside WSL: bash scripts/docker/build_sdl3_armhf.sh
set -euo pipefail

NAME="${DOS_BUILD_CONTAINER:-dos-mister-build}"
SDL_TAG="${DOS_SDL_TAG:-release-3.4.22}"

docker exec "$NAME" bash -lc "
set -euo pipefail
cd /src
[ -d SDL3-src/.git ] || git clone -q --depth 1 --branch $SDL_TAG https://github.com/libsdl-org/SDL.git SDL3-src
cmake -S SDL3-src -B build-armhf/sdl3 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/port/cmake/mister-armhf.cmake \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/src/armhf-prefix \
  -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
  -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF \
  -DSDL_VULKAN=OFF -DSDL_GPU=OFF -DSDL_RENDER_GPU=OFF -DSDL_CAMERA=OFF -DSDL_DIALOG=OFF \
  -DSDL_ALSA=ON -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF \
  -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBUDEV=OFF -DSDL_HIDAPI_LIBUSB=OFF
cmake --build build-armhf/sdl3 --parallel
cmake --install build-armhf/sdl3
file /src/armhf-prefix/lib/libSDL3.so.0* 2>/dev/null || ls -la /src/armhf-prefix/lib
"
