#!/bin/sh
# Builds build/PitchTimer.exe with MinGW gcc (Git Bash on Windows).
set -e
cd "$(dirname "$0")"
mkdir -p build/stub
# MinGW links its own default manifest; an empty stand-in found first via -B
# keeps ours (DPI awareness, common controls v6) the only one.
echo "" | gcc -x c -c - -o build/stub/default-manifest.o
windres res/app.rc -O coff -o build/app.res
gcc -B build/stub/ -std=c11 -Os -s -Wall -Wextra -Wno-missing-field-initializers -municode -mwindows \
    -o build/PitchTimer.exe src/timer.c build/app.res \
    -luser32 -lgdi32 -lshell32 -lcomctl32 -lwinmm -ladvapi32
ls -l build/PitchTimer.exe
