#!/usr/bin/env bash
set -euo pipefail

OUT_DIR="${1:?Usage: build_min_ffmpeg_unix.sh <output_dir>}"
WORK="/tmp/c1337_ffbuild_unix"
PREFIX="$WORK/prefix"
OS="$(uname -s)"

if [ "$OS" = "Darwin" ]; then
    JOBS="$(sysctl -n hw.ncpu)"
    CXXLIB="-lc++"
else
    JOBS="$(nproc)"
    CXXLIB="-lstdc++"
fi

export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"
mkdir -p "$WORK" "$PREFIX" "$OUT_DIR"
cd "$WORK"

echo "=== [1/3] Building libx264 (static, 8-bit) ==="
if [ ! -f "$PREFIX/lib/libx264.a" ]; then
    [ -d x264 ] || git clone --depth 1 https://code.videolan.org/videolan/x264.git
    cd x264
    ./configure \
        --prefix="$PREFIX" \
        --enable-static \
        --enable-pic \
        --disable-cli \
        --disable-opencl \
        --disable-lavf \
        --disable-swscale \
        --disable-ffms \
        --disable-gpac \
        --disable-lsmash \
        --bit-depth=8 \
        --extra-cflags="-O2"
    make -j"$JOBS"
    make install
    cd "$WORK"
fi

echo "=== [2/3] Building zimg (static, HDR zscale) ==="
if [ ! -f "$PREFIX/lib/libzimg.a" ]; then
    [ -d zimg ] || git clone --depth 1 --branch release-3.0.5 https://github.com/sekrit-twc/zimg.git
    cd zimg
    ./autogen.sh
    ./configure \
        --prefix="$PREFIX" \
        --enable-static \
        --disable-shared \
        CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC"
    make -j"$JOBS"
    make install
    cd "$WORK"
fi

echo "=== [3/3] Building minimal static FFmpeg + FFprobe ($OS) ==="
[ -d ffmpeg ] || git clone --depth 1 --branch n7.1.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
cd ffmpeg
make distclean >/dev/null 2>&1 || true

./configure \
    --prefix="$PREFIX" \
    --pkg-config-flags="--static" \
    --extra-cflags="-I$PREFIX/include -Os" \
    --extra-ldflags="-L$PREFIX/lib" \
    --extra-libs="$CXXLIB -lpthread -lm" \
    --enable-gpl \
    --enable-static \
    --disable-shared \
    --enable-small \
    --disable-debug \
    --disable-doc \
    --disable-ffplay \
    --disable-avdevice \
    --disable-postproc \
    --disable-network \
    --disable-autodetect \
    --enable-zlib \
    --enable-libx264 \
    --enable-libzimg \
    --disable-everything \
    --enable-protocol=file,pipe \
    --enable-demuxer=mov,matroska,avi,asf,flv,mpegts,mpegps,ogg,concat,image2,image2pipe,jpeg_pipe,png_pipe,bmp_pipe,webp_pipe,tiff_pipe,gif \
    --enable-muxer=mp4,mov,image2,mjpeg,rawvideo,pcm_s16le \
    --enable-parser=h264,hevc,vp8,vp9,mpeg4video,mjpeg,png,bmp,webp,aac,mpegaudio,opus,vorbis,ac3,flac \
    --enable-decoder=h264,hevc,mpeg4,vp8,vp9,msmpeg4v3,wmv1,wmv2,wmv3,vc1,flv,h263,mjpeg,theora,mpeg2video,rawvideo,prores,png,bmp,webp,tiff,gif,aac,mp3,mp3float,opus,vorbis,ac3,eac3,flac,alac,wmav1,wmav2,amrnb,amrwb,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s32le,pcm_u8,pcm_f32le,pcm_mulaw,pcm_alaw,adpcm_ima_qt,adpcm_ms \
    --enable-encoder=libx264,aac,mjpeg,bmp,rawvideo,pcm_s16le \
    --enable-filter=scale,crop,pad,setsar,fps,format,aformat,null,anull,anullsrc,atrim,split,overlay,drawbox,concat,aresample,setpts,asetpts,zscale,tonemap,transpose,hflip,vflip,copy,acopy \
    --enable-bsf=aac_adtstoasc,h264_mp4toannexb,hevc_mp4toannexb,extract_extradata,null

make -j"$JOBS" ffmpeg ffprobe
if [ "$OS" = "Darwin" ]; then
    strip -x ffmpeg ffprobe
else
    strip -s ffmpeg ffprobe
fi
cp ffmpeg ffprobe COPYING.GPLv3 "$OUT_DIR/"
ls -lh "$OUT_DIR/ffmpeg" "$OUT_DIR/ffprobe"
