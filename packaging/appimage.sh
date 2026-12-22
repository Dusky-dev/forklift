#!/bin/bash
# Makes an AppImage from the Arch package: appimage.sh <package> <version>.
# Run on the system the package was built on, with its dependencies installed.
# The AppImage leaves out the root helper, which only works when it is installed.
set -euo pipefail

package=$(realpath "$1")
qml=$(realpath "$(dirname "$0")/../qml")
version=$2
out=$PWD
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

mkdir AppDir
bsdtar -xf "$package" -C AppDir usr
# Not the helper and its polkit actions, and not the title bar plugin, which
# belongs to the Plasma of the computer it runs on.
rm -r AppDir/usr/lib/cachyos-pi AppDir/usr/share/polkit-1
# the themes are looked for next to the program
mkdir AppDir/usr/bin/cachyos-pi-data
cp -r AppDir/usr/share/cachyos-pi/themes AppDir/usr/bin/cachyos-pi-data/
sed -i 's|^Exec=/usr/bin/|Exec=|' AppDir/usr/share/applications/cachyos-pi.desktop

# releases that do not change, checked before they run
fetch() {
  curl -sSfL -o "$1.AppImage" "https://github.com/linuxdeploy/$1/releases/download/$2/$1-x86_64.AppImage"
  echo "$3  $1.AppImage" | sha256sum -c
  chmod +x "$1.AppImage"
}
fetch linuxdeploy 1-alpha-20251107-1 c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
fetch linuxdeploy-plugin-qt 1-alpha-20250213-1 15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724

# no FUSE in containers; their strip is too old for the libraries of Arch
export APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1
export QMAKE=/usr/bin/qmake6 QML_SOURCES_PATHS="$qml"
export EXTRA_PLATFORM_PLUGINS="libqwayland.so;libqoffscreen.so"
export EXTRA_QT_PLUGINS="wayland-decoration-client;wayland-graphics-integration-client;wayland-shell-integration"
export LINUXDEPLOY_OUTPUT_VERSION=$version
export LDAI_OUTPUT="$out/forklift-$version-x86_64.AppImage"
./linuxdeploy.AppImage --appdir AppDir --plugin qt --output appimage \
  --desktop-file AppDir/usr/share/applications/cachyos-pi.desktop
