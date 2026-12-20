#!/bin/sh
# Builds SDR Pro.
#   ./build.sh          the app for the Cardputer into out/ (needs aarch64-linux-gnu-g++; SPKG runs this)
#   ./build.sh native   build/sdr_pro for this computer, with a simulated receiver
#   ./build.sh test     builds and runs the tests on this computer
set -eu
cd "$(dirname "$0")"
FLAGS="-std=c++17 -O3 -ffast-math -Wall -Wextra"
APP="src/analysis.cpp src/calibrate.cpp src/decode.cpp src/dmr_voice.cpp src/radio_ids.cpp src/sound.cpp src/audio.cpp src/bandplan.cpp src/dsp.cpp src/engine.cpp src/source_sim.cpp src/source_v4l2.cpp src/store.cpp"
# mbelib, the AMBE+2 speech decoder, is C (ISC licence; see src/mbelib/COPYRIGHT).
MBE="src/mbelib/mbelib.c src/mbelib/ambe3600x2450.c src/mbelib/ecc.c"
CFLAGS="-O2 -w"
UI="src/main.cpp src/ui.cpp src/gfx.cpp src/platform.cpp src/keep_awake.cpp"
case "${1:-device}" in
native)
    mkdir -p build/mbe
    for f in $MBE; do ${CC:-cc} $CFLAGS -c -o build/mbe/$(basename $f .c).o $f; done
    ${CXX:-c++} $FLAGS -o build/sdr_pro $APP $UI build/mbe/*.o -lpthread
    ;;
test)
    mkdir -p build
    ${CXX:-c++} $FLAGS -fsyntax-only -Isrc $UI
    mkdir -p build/mbe
    for f in $MBE; do ${CC:-cc} $CFLAGS -c -o build/mbe/$(basename $f .c).o $f; done
    ${CXX:-c++} $FLAGS -Isrc -o build/tests tests/test_main.cpp $APP build/mbe/*.o -lpthread
    cd build && ./tests
    ;;
device)
    rm -rf out
    mkdir -p out/bin out/share out/mbe
    for f in $MBE; do ${CROSS_CC:-aarch64-linux-gnu-gcc} $CFLAGS -mcpu=cortex-a53 -c -o out/mbe/$(basename $f .c).o $f; done
    ${CROSS_CXX:-aarch64-linux-gnu-g++} $FLAGS -mcpu=cortex-a53 -static -s -o out/bin/sdr_pro $APP $UI out/mbe/*.o -Wl,--whole-archive -lpthread -Wl,--no-whole-archive
    rm -rf out/mbe
    cp assets/icon.png out/share/icon.png
    sh tools/dmr_ids.sh out/share/dmrids.txt
    ;;
*) echo "usage: $0 [native|test]" >&2; exit 2 ;;
esac
