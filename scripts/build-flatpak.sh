#!/usr/bin/env bash
# Build obs-multistream against a Flatpak OBS install, using the matching
# Freedesktop SDK. Produces build/obs-multistream.so and installs it into the
# Flatpak OBS per-user plugin directory.
#
# Requires: flatpak with com.obsproject.Studio and org.freedesktop.Sdk//<ver>.
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
OBS_FILES="$(flatpak info --show-location com.obsproject.Studio)/files"
SDK_VER="$(flatpak info com.obsproject.Studio | sed -n 's/.*org.freedesktop.Sdk\/x86_64\/\([0-9.]*\).*/\1/p' | head -1)"
SDK_VER="${SDK_VER:-26.08}"

# The Flatpak app store (/var/lib/flatpak) is shadowed inside the SDK sandbox,
# so copy the OBS SDK bits (headers, libs, Qt cmake + host tools) to a
# host-visible dir. Qt's cmake is relocatable; we only need moc.
SDK_COPY="$HOME/.cache/ms-obs-sdk"
if [ ! -f "$SDK_COPY/lib/cmake/Qt6/Qt6Config.cmake" ]; then
  echo "Copying OBS SDK subtree to $SDK_COPY ..."
  rm -rf "$SDK_COPY"; mkdir -p "$SDK_COPY"
  cp -a "$OBS_FILES/include" "$SDK_COPY/"
  cp -a "$OBS_FILES/lib"     "$SDK_COPY/"
  cp -a "$OBS_FILES/libexec" "$SDK_COPY/"
  mkdir -p "$SDK_COPY/bin"
  # The OBS bundle ships only 'moc'; stub the other Qt host tools the cmake
  # targets reference (rcc/uic/qtpaths/...), which we never invoke.
  grep -rhoE '\$\{_IMPORT_PREFIX\}/(libexec/qt|bin)/[A-Za-z0-9_.-]+' \
    "$SDK_COPY"/lib/cmake/*/*-relwithdebinfo.cmake 2>/dev/null \
    | sed "s#\${_IMPORT_PREFIX}#$SDK_COPY#" | sort -u | while read -r f; do
      [ -e "$f" ] || { printf '#!/bin/sh\nexit 0\n' >"$f"; chmod +x "$f"; }
    done
fi

cat >"$PROJECT_DIR/.build-inner.sh" <<INNER
set -e
export PATH="$SDK_COPY/libexec/qt:\$PATH"
export CMAKE_PREFIX_PATH="$SDK_COPY"
cd "$PROJECT_DIR"
rm -rf build && mkdir build && cd build
cmake .. -G Ninja \
  -DOBS_ROOT="$SDK_COPY" \
  -DQt6_DIR="$SDK_COPY/lib/cmake/Qt6" \
  -DQT_HOST_PATH="$SDK_COPY" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo
ninja
INNER

flatpak run --filesystem=host --command=bash "org.freedesktop.Sdk//$SDK_VER" "$PROJECT_DIR/.build-inner.sh"
rm -f "$PROJECT_DIR/.build-inner.sh"

# Install into the Flatpak OBS per-user plugin dir.
PLUG="$HOME/.var/app/com.obsproject.Studio/config/obs-studio/plugins/obs-multistream"
mkdir -p "$PLUG/bin/64bit" "$PLUG/data/locale"
cp -v "$PROJECT_DIR/build/obs-multistream.so" "$PLUG/bin/64bit/"
cp -av "$PROJECT_DIR/data/." "$PLUG/data/"
echo "Instalado en $PLUG"
echo "Reinicia OBS y activa el dock 'MultiStream' desde el menú Docks."
