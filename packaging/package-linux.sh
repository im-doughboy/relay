#!/usr/bin/env bash
# Package Relay for Linux as an AppImage (one file that runs on most distributions):
#
#     ./packaging/package-linux.sh
#
# Needs Qt 6 (qmake on the PATH, or QMAKE set), libmpv and the other libraries
# Relay builds with, and wget. Makes dist/Relay-<version>-linux-x86_64.AppImage.
# To update, replace the file; settings live in ~/.config/Relay and
# ~/.local/share/Relay and are kept.
set -euo pipefail

cd "$(dirname "$0")/.."
ROOT=$PWD
VERSION=$(sed -n 's/^project(Relay VERSION \([0-9][0-9.]*\).*/\1/p' CMakeLists.txt)
BUILD=build-release
DIST=$ROOT/dist
TOOLS=$ROOT/build-tools
APPDIR=$DIST/AppDir

cmake -S . -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DRELAY_BUILD_TESTS=OFF -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp "$BUILD/relay" "$APPDIR/usr/bin/relay"
cp packaging/icons/relay.png "$APPDIR/usr/share/icons/hicolor/256x256/apps/relay.png"
cat > "$APPDIR/usr/share/applications/relay.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Relay
Comment=IPTV player
Exec=relay %u
Icon=relay
Categories=AudioVideo;Video;Player;TV;
MimeType=x-scheme-handler/relay;
EOF

# Qt's database plugins other than SQLite need libraries Relay doesn't use
# (Mimer, ODBC, MySQL…): out of the way while it's packaged.
QMAKE=${QMAKE:-$(command -v qmake6 || command -v qmake)}
SQLDRIVERS=$("$QMAKE" -query QT_INSTALL_PLUGINS)/sqldrivers
ASIDE=$(mktemp -d)
restore() { [ -d "$ASIDE" ] && find "$ASIDE" -name 'libqsql*.so' -exec mv {} "$SQLDRIVERS"/ \; ; rm -rf "$ASIDE"; }
trap restore EXIT
if [ -w "$SQLDRIVERS" ]; then
    find "$SQLDRIVERS" -name 'libqsql*.so' ! -name 'libqsqlite.so' -exec mv {} "$ASIDE"/ \;
fi

# linuxdeploy gathers Qt (its QML modules too) and every library Relay needs.
mkdir -p "$TOOLS"
for tool in linuxdeploy-x86_64.AppImage linuxdeploy-plugin-qt-x86_64.AppImage; do
    [ -x "$TOOLS/$tool" ] && continue
    repo=${tool%-x86_64.AppImage}
    wget -q -O "$TOOLS/$tool" "https://github.com/linuxdeploy/$repo/releases/download/continuous/$tool"
    chmod +x "$TOOLS/$tool"
done
export QML_SOURCES_PATHS=$ROOT/qml
export EXTRA_QT_MODULES="sql;network;concurrent;opengl"
export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"
export APPIMAGE_EXTRACT_AND_RUN=1   # no FUSE needed (build machines)
export LDAI_OUTPUT=$DIST/Relay-$VERSION-linux-x86_64.AppImage
export NO_STRIP=1
rm -f "$LDAI_OUTPUT"
"$TOOLS/linuxdeploy-x86_64.AppImage" --appdir "$APPDIR" --plugin qt --output appimage \
    -d "$APPDIR/usr/share/applications/relay.desktop" -i "$APPDIR/usr/share/icons/hicolor/256x256/apps/relay.png"
echo "Done: $LDAI_OUTPUT"
