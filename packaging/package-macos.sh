#!/usr/bin/env bash
# Package Relay for macOS (Homebrew Qt and mpv):
#
#     ./packaging/package-macos.sh
#
# Makes dist/Relay.app (with Qt and mpv inside) and dist/Relay-<version>-macos.dmg.
# To update, open the new .dmg and drag Relay over the old one; your playlists
# and settings live in ~/Library and are kept.
#
# Signed with a Developer ID and notarized when these are set (the GitHub build
# takes them from the repository's secrets; see .github/workflows/macos.yml):
# MACOS_CERTIFICATE (base64 .p12), MACOS_CERTIFICATE_PASSWORD, APPLE_ID,
# APPLE_TEAM_ID, APPLE_APP_PASSWORD. Otherwise it's signed ad hoc.
set -euo pipefail

cd "$(dirname "$0")/.."
ROOT=$PWD
VERSION=$(sed -n 's/^project(Relay VERSION \([0-9][0-9.]*\).*/\1/p' CMakeLists.txt)
QT_PREFIX=$(brew --prefix qt)
BUILD=build-release
DIST=$ROOT/dist

# 15.0: the Homebrew libraries inside are built for it, and it fills Info.plist's LSMinimumSystemVersion.
# Homebrew's own folder too, where CMake finds libmpv when pkg-config can't give it.
cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DRELAY_BUILD_TESTS=OFF \
      -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
      -DCMAKE_PREFIX_PATH="$QT_PREFIX;$(brew --prefix)" -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
# As many files at once as the Mac has cores. A bare -j sets make no limit, and
# compiling all of Relay at once is more than a small Mac's memory can hold.
cmake --build "$BUILD" -j "$(sysctl -n hw.ncpu)"

rm -rf "$DIST/Relay.app"
mkdir -p "$DIST"
cmake --install "$BUILD" --prefix "$DIST"

# Qt, QML modules and the Homebrew libraries (mpv and what it uses).
"$QT_PREFIX/bin/macdeployqt" "$DIST/Relay.app" -qmldir="$ROOT/qml" -always-overwrite

# Homebrew's SDL2 is sdl2-compat, which loads SDL3 as Relay starts; without it, a
# message box stops Relay before it opens. Nothing links SDL3, so macdeployqt leaves
# it out: it goes beside SDL2, under both names sdl2-compat may look for.
FRAMEWORKS=$DIST/Relay.app/Contents/Frameworks
SDL3=$(brew --prefix sdl3)/lib/libSDL3.dylib
if [ -e "$FRAMEWORKS/libSDL2-2.0.0.dylib" ] && [ -f "$SDL3" ]; then
    cp -L "$SDL3" "$FRAMEWORKS/libSDL3.0.dylib"
    chmod u+w "$FRAMEWORKS/libSDL3.0.dylib"
    install_name_tool -id @rpath/libSDL3.0.dylib "$FRAMEWORKS/libSDL3.0.dylib"
    ln -sf libSDL3.0.dylib "$FRAMEWORKS/libSDL3.dylib"
fi

IDENTITY=-
if [ -n "${MACOS_CERTIFICATE:-}" ]; then
    # A keychain of its own for the signing certificate, gone afterwards.
    KEYCHAIN=$RUNNER_TEMP/relay-signing.keychain-db
    KEYPASS=$(openssl rand -hex 16)
    echo "$MACOS_CERTIFICATE" | base64 --decode > "$RUNNER_TEMP/cert.p12"
    security create-keychain -p "$KEYPASS" "$KEYCHAIN"
    security set-keychain-settings -lut 3600 "$KEYCHAIN"
    security unlock-keychain -p "$KEYPASS" "$KEYCHAIN"
    security import "$RUNNER_TEMP/cert.p12" -k "$KEYCHAIN" -P "$MACOS_CERTIFICATE_PASSWORD" -T /usr/bin/codesign
    security set-key-partition-list -S apple-tool:,apple: -s -k "$KEYPASS" "$KEYCHAIN" >/dev/null
    security list-keychains -d user -s "$KEYCHAIN" $(security list-keychains -d user | tr -d '"')
    rm -f "$RUNNER_TEMP/cert.p12"
    IDENTITY=$(security find-identity -v -p codesigning "$KEYCHAIN" | sed -n 's/.*"\(Developer ID Application:[^"]*\)".*/\1/p' | head -1)
    [ -n "$IDENTITY" ] || { echo "No Developer ID Application certificate in MACOS_CERTIFICATE"; exit 1; }
    # Each library and plugin first, then the app (with the hardened runtime notarizing needs).
    find "$DIST/Relay.app/Contents" -type f \( -name '*.dylib' -o -name '*.so' \) -exec \
        codesign --force --timestamp --options runtime --sign "$IDENTITY" {} \;
    find "$DIST/Relay.app/Contents/Frameworks" -maxdepth 1 -name '*.framework' -exec \
        codesign --force --timestamp --options runtime --sign "$IDENTITY" {} \;
    codesign --force --timestamp --options runtime --sign "$IDENTITY" "$DIST/Relay.app"
else
    # Ad hoc: fine for your own Macs; others need System Settings > Privacy & Security > Open Anyway the first time
    # (macOS 15 removed right-click > Open).
    codesign --force --deep --sign - "$DIST/Relay.app"
fi

DMG=$DIST/Relay-$VERSION-macos.dmg
rm -f "$DMG"
STAGE=$(mktemp -d)
cp -R "$DIST/Relay.app" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
# A few tries: macOS's malware check can hold the folder for a moment, and hdiutil
# then gives up with "Resource busy" (it happens on GitHub's Macs).
for try in 1 2 3 4 5; do
    hdiutil create -volname "Relay $VERSION" -srcfolder "$STAGE" -ov -format UDZO "$DMG" >/dev/null && break
    [ "$try" -lt 5 ] || exit 1
    echo "Making the disk image failed; trying again"
    sleep 10
done
rm -rf "$STAGE"

if [ "$IDENTITY" != "-" ] && [ -n "${APPLE_ID:-}" ]; then
    codesign --force --timestamp --sign "$IDENTITY" "$DMG"
    xcrun notarytool submit "$DMG" --apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID" \
        --password "$APPLE_APP_PASSWORD" --wait
    xcrun stapler staple "$DMG"
fi
echo "Done: $DMG"
