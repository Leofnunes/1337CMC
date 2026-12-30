#!/usr/bin/env bash
set -euo pipefail

WORK=/tmp/wacomp_ffbuild
PREFIX="$WORK/prefix"
OUT_WIN="/mnt/c/Users/Leandro/Documentos/Projetos/min_ffmpeg"
HOST="x86_64-w64-mingw32"
JOBS="$(nproc)"

# Use POSIX thread variant so C++11 <thread>/<mutex> in zimg works, and link everything statically
export CC="${HOST}-gcc-posix"
export CXX="${HOST}-g++-posix"
export AR="${HOST}-ar"
export RANLIB="${HOST}-ranlib"
export STRIP="${HOST}-strip"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"

mkdir -p "$WORK" "$PREFIX" "$OUT_WIN"
cd "$WORK"

echo "=== [1/4] Building zlib (static) ==="
if [ ! -f "$PREFIX/lib/libz.a" ]; then
    [ -d zlib ] || git clone --depth 1 --branch v1.3.1 https://github.com/madler/zlib.git
    cd zlib
    make -f win32/Makefile.gcc PREFIX="${HOST}-" CC="$CC" AR="$AR" RC="${HOST}-windres" -j"$JOBS" libz.a
    mkdir -p "$PREFIX/include" "$PREFIX/lib"
    cp zlib.h zconf.h "$PREFIX/include/"
    cp libz.a "$PREFIX/lib/"
    cd "$WORK"
fi

echo "=== [2/4] Building libx264 (static, 8-bit, asm) ==="
if [ ! -f "$PREFIX/lib/libx264.a" ]; then
    [ -d x264 ] || git clone --depth 1 https://code.videolan.org/videolan/x264.git
    cd x264
    ./configure \
        --host="$HOST" \
        --cross-prefix="${HOST}-" \
        --prefix="$PREFIX" \
        --enable-static \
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

echo "=== [3/4] Building zimg (static, for HDR zscale) ==="
if [ ! -f "$PREFIX/lib/libzimg.a" ]; then
    [ -d zimg ] || git clone --depth 1 --branch release-3.0.5 https://github.com/sekrit-twc/zimg.git
    cd zimg
    ./autogen.sh
    ./configure \
        --host="$HOST" \
        --prefix="$PREFIX" \
        --enable-static \
        --disable-shared \
        CFLAGS="-O2" CXXFLAGS="-O2"
    make -j"$JOBS"
    make install
    cd "$WORK"
fi

echo "=== [4/4] Building minimal static FFmpeg + FFprobe ==="
[ -d ffmpeg ] || git clone --depth 1 --branch n7.1.1 https://github.com/FFmpeg/FFmpeg.git ffmpeg
cd ffmpeg
make distclean >/dev/null 2>&1 || true

./configure \
    --arch=x86_64 \
    --target-os=mingw32 \
    --cross-prefix="${HOST}-" \
    --cc="$CC" \
    --cxx="$CXX" \
    --pkg-config=pkg-config \
    --pkg-config-flags="--static" \
    --prefix="$PREFIX" \
    --extra-cflags="-I$PREFIX/include -Os" \
    --extra-ldflags="-L$PREFIX/lib -static -static-libgcc -static-libstdc++" \
    --extra-libs="-lstdc++ -lpthread -lm" \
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

make -j"$JOBS" ffmpeg.exe ffprobe.exe
"$STRIP" -s ffmpeg.exe ffprobe.exe
cp ffmpeg.exe ffprobe.exe COPYING.GPLv3 "$OUT_WIN/"
ls -lh "$OUT_WIN/ffmpeg.exe" "$OUT_WIN/ffprobe.exe"
echo "DONE_MIN_FFMPEG"
