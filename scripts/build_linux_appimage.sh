#!/usr/bin/env bash
set -euo pipefail

OUT_DIR="${1:-$PWD/releases}"
REPO_DIR="${2:-$(cd "$(dirname "$0")/.." && pwd)}"
VERSION="${3:-1.1.0}"
WORK="/tmp/c1337_linux_pkg"
JOBS="$(nproc)"

mkdir -p "$WORK" "$OUT_DIR"

echo "=== [1/4] Building 1337cmc (Linux x86_64) ==="
rm -rf "$WORK/build"
cmake -S "$REPO_DIR" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$WORK/build" -j"$JOBS"
strip -s "$WORK/build/1337cmc"

echo "=== [2/4] Building minimal static FFmpeg & FFprobe (Linux x86_64) ==="
sed 's/\r$//' "$REPO_DIR/scripts/build_min_ffmpeg_unix.sh" > "$WORK/build_ff.sh"
chmod +x "$WORK/build_ff.sh"
"$WORK/build_ff.sh" "$WORK/ff_linux"

echo "=== [3/4] Assembling AppDir & Portable tar.gz ==="
rm -rf "$WORK/AppDir" "$WORK/1337CMC"
mkdir -p "$WORK/AppDir/usr/bin" "$WORK/1337CMC"

cp "$WORK/build/1337cmc" "$WORK/AppDir/usr/bin/"
cp "$WORK/ff_linux/ffmpeg" "$WORK/ff_linux/ffprobe" "$WORK/AppDir/usr/bin/"
cp "$WORK/ff_linux/COPYING.GPLv3" "$WORK/AppDir/FFMPEG_LICENSE.txt"
cp "$REPO_DIR/assets/icon.png" "$WORK/AppDir/1337cmc.png"
chmod +x "$WORK/AppDir/usr/bin/1337cmc" "$WORK/AppDir/usr/bin/ffmpeg" "$WORK/AppDir/usr/bin/ffprobe"

cat > "$WORK/AppDir/1337cmc.desktop" << 'EOF'
[Desktop Entry]
Type=Application
Name=1337CMC
Comment=Video compression, clipping and cropping
Exec=1337cmc
Icon=1337cmc
Categories=AudioVideo;Video;
Terminal=false
EOF

cat > "$WORK/AppDir/AppRun" << 'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "${0}")")"
exec "$HERE/usr/bin/1337cmc" "$@"
EOF
chmod +x "$WORK/AppDir/AppRun"

# Portable tar.gz
cp "$WORK/build/1337cmc" "$WORK/ff_linux/ffmpeg" "$WORK/ff_linux/ffprobe" "$WORK/1337CMC/"
cp "$WORK/ff_linux/COPYING.GPLv3" "$WORK/1337CMC/FFMPEG_LICENSE.txt"
cp "$REPO_DIR/README.md" "$WORK/1337CMC/"
tar -czf "$OUT_DIR/1337CMC_Linux_x86_64_v${VERSION}.tar.gz" -C "$WORK" 1337CMC

echo "=== [4/4] Packaging AppImage ==="
if [ ! -x "$WORK/appimagetool" ]; then
    curl -fsSL -o "$WORK/appimagetool" https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
    chmod +x "$WORK/appimagetool"
fi
ARCH=x86_64 "$WORK/appimagetool" --appimage-extract-and-run "$WORK/AppDir" "$OUT_DIR/1337CMC_Linux_x86_64_v${VERSION}.AppImage"
chmod +x "$OUT_DIR/1337CMC_Linux_x86_64_v${VERSION}.AppImage"

echo "=== VERIFYING BINARIES ==="
"$WORK/ff_linux/ffmpeg" -version | head -n 1
"$WORK/ff_linux/ffprobe" -version | head -n 1
ldd "$WORK/ff_linux/ffmpeg" || true
ls -lh "$OUT_DIR/1337CMC_Linux_x86_64_v${VERSION}.AppImage" "$OUT_DIR/1337CMC_Linux_x86_64_v${VERSION}.tar.gz"
echo "DONE_LINUX_RELEASE"
