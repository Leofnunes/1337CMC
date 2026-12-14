@echo off
setlocal
cd /d "%~dp0\.."
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build build -j || exit /b 1
echo OK: build\1337-Cutter-Merger-Compressor.exe
