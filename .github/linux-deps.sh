#!/bin/sh
# Installs what the linux presets need on Debian and Ubuntu. Extra arguments are more packages.
set -e
SUDO=$(command -v sudo || true)
export DEBIAN_FRONTEND=noninteractive
$SUDO apt-get update
$SUDO apt-get install -y --no-install-recommends ca-certificates git cmake \
  build-essential ninja-build pkg-config zlib1g-dev libvorbis-dev libopenal-dev \
  libgles-dev libsquish-dev libssl-dev libcurl4-openssl-dev nlohmann-json3-dev libspeexdsp-dev libgtest-dev \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev \
  libwayland-dev libxkbcommon-dev wayland-protocols libdecor-0-dev libegl-dev libdrm-dev libgbm-dev \
  libpulse-dev libasound2-dev libpipewire-0.3-dev libdbus-1-dev libudev-dev "$@"
# Ubuntu LTS has no SDL 3 package. The version matches the one vcpkg gives the other platforms.
SDL_VERSION=3.4.20
if ! grep -qs "\"$SDL_VERSION\"" /usr/local/lib/cmake/SDL3/SDL3ConfigVersion.cmake; then
  rm -rf /tmp/SDL
  git clone --depth 1 -b release-$SDL_VERSION https://github.com/libsdl-org/SDL /tmp/SDL
  cmake -S /tmp/SDL -B /tmp/SDL/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local \
    -DCMAKE_INSTALL_LIBDIR=lib -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
  cmake --build /tmp/SDL/build
  $SUDO cmake --install /tmp/SDL/build
fi
