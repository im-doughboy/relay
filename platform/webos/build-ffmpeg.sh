#!/bin/bash
# Builds the small static FFmpeg Relay uses on webOS: network, demuxers and
# parsers, and the video decoders and scaler for multi-view's extra tiles (the
# TV's own player decodes the main picture; it gives an app only one).
# Built for speed, not size: the tiles are decoded on the TV's processor.
# Also DASH (with a small static libxml2, built here first: the SDK's needs
# ICU, the TV's is another version) and MPEG-TS out, for protected (ClearKey)
# channels, which Relay decrypts and hands to the TV's player as MPEG-TS.
# Usage: platform/webos/build-ffmpeg.sh <webos-sdk-dir> <ffmpeg-source-dir> <prefix>
set -euo pipefail
SDK=$(cd "$1" && pwd); SRC=$(cd "$2" && pwd); PREFIX=$3
mkdir -p "$PREFIX"; PREFIX=$(cd "$PREFIX" && pwd)

XML=2.15.4; XML_SHA256=98087fd181d9070724f3fbc65c7377db03038eb92bd882374daff44940138821
XSRC=$(mktemp -d); trap 'rm -rf "$XSRC"' EXIT
curl -fsSL -o "$XSRC/x.tar.xz" "https://download.gnome.org/sources/libxml2/${XML%.*}/libxml2-$XML.tar.xz"
echo "$XML_SHA256  $XSRC/x.tar.xz" | sha256sum -c -
tar xJf "$XSRC/x.tar.xz" -C "$XSRC"
( cd "$XSRC/libxml2-$XML" &&
  CC="$SDK/bin/arm-webos-linux-gnueabi-gcc" ./configure --host=arm-webos-linux-gnueabi --prefix="$PREFIX"     --enable-static --disable-shared --with-pic --without-python --without-icu --without-zlib --without-lzma     --without-http --without-modules --without-debug >/dev/null &&
  make -j"$(nproc)" >/dev/null && make install >/dev/null )

cd "$SRC"
mkdir -p doc/examples && touch -a doc/Makefile doc/examples/Makefile
PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig" PKG_CONFIG_SYSROOT_DIR= ./configure --prefix="$PREFIX" --enable-cross-compile --cross-prefix="$SDK/bin/arm-webos-linux-gnueabi-" \
  --arch=arm --target-os=linux --sysroot="$SDK/arm-webos-linux-gnueabi/sysroot" \
  --enable-static --disable-shared --enable-pic --disable-programs --disable-doc \
  --disable-everything --disable-autodetect --disable-debug --enable-network --enable-zlib --enable-openssl \
  --enable-protocol=http,https,tls,tcp,file,hls,crypto \
  --enable-demuxer=mpegts,hls,flv,mov,matroska,aac,ac3,eac3,h264,hevc,dash --enable-muxer=mpegts   --enable-libxml2 --pkg-config=pkg-config --pkg-config-flags=--static \
  --enable-parser=h264,hevc,mpegvideo,aac,aac_latm,ac3,mpegaudio \
  --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc \
  --enable-decoder=aac,aac_latm,ac3,eac3,mp2,mp3,h264,hevc,mpeg2video --enable-swresample --enable-swscale \
  --disable-avdevice --disable-avfilter
make -j"$(nproc)" && make install
