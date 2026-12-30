1337CMC
by 1337Games

Free and lightweight desktop software for compressing images and videos, cutting videos into multiple clips, cropping video and image areas, and merging different videos into a single file.

Built with C++ and Dear ImGui (GLFW + OpenGL3) for Windows and Linux, powered by a minimal static FFmpeg build with no external runtime dependencies.

Features

Compress:
Compress images (JPG, PNG, WebP, BMP, TIFF) and videos (MP4, MOV, MKV, AVI, WMV, WebM, 3GP, M4V, FLV) in batch with drag and drop.
Includes five compression presets: Light, Medium, High, WhatsApp (720p, compact), and Telegram (1080p, high sharpness).
Automatically removes metadata, handles transparent PNGs onto a white background, preserves mono audio, converts 10-bit HDR (PQ/HLG) videos to SDR, and skips files that are already smaller than the compressed output.
Supports optional visual area cropping.

![Compress](screenshots/compress.png)

Create Clips:
Visual multi-clip editor inspired by VidCutter.
Includes real-time video and audio playback (Play/Pause with Spacebar and Mute toggle) so you can watch and mark clip start and end points live.
Mark multiple start and end segments on the timeline, reorder or remove clips, jump directly to any segment, and optionally draw a crop area over the frame.
Export clips joined into one video or saved as separate files, with an optional fast cut mode (stream copy without re-encoding).

![Create Clips](screenshots/clips.png)

Merge Videos:
Join two or more different videos in any order.
Automatically normalizes different resolutions (preserving aspect ratio without distortion), frame rates, and audio tracks (including mixing silent videos with videos that have audio).
Also includes a fast merge option without re-encoding for videos that share the same format.

![Merge Videos](screenshots/merge.png)

Languages

Built-in support for Portuguese, English, Spanish, Italian, French, German, and Japanese, with automatic system language detection and live switching inside the app.

Building from source

Requires CMake, a C++17 compiler, and OpenGL development libraries. GLFW and Dear ImGui are fetched automatically by CMake.

Windows (MinGW-w64):
Run scripts/build_windows.bat

Linux:
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

Or build the self-contained AppImage directly with scripts/build_linux_appimage.sh.

Place ffmpeg and ffprobe in the same folder as the compiled executable (or in PATH). A script to compile a minimal static Windows FFmpeg build is included in scripts/build_min_ffmpeg.sh.

License

Source code is licensed under the MIT License (see LICENSE).
Bundled FFmpeg binaries in release packages are distributed under GNU GPL v3 (see THIRD_PARTY_NOTICES.txt).
