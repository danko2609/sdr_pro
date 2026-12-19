#!/bin/sh
# Builds SDR Pro.
#   ./build.sh          the app for the Cardputer into out/ (needs aarch64-linux-gnu-g++; SPKG runs this)
#   ./build.sh native   build/sdr_pro for this computer, with a simulated receiver
#   ./build.sh test     builds and runs the tests on this computer
set -eu
cd "$(dirname "$0")"
FLAGS="-std=c++17 -O3 -ffast-math -Wall -Wextra"
APP="src/analysis.cpp src/decode.cpp src/sound.cpp src/audio.cpp src/bandplan.cpp src/dsp.cpp src/engine.cpp src/source_sim.cpp src/source_v4l2.cpp src/store.cpp"
UI="src/main.cpp src/ui.cpp src/gfx.cpp src/platform.cpp src/keep_awake.cpp"
case "${1:-device}" in
native)
    mkdir -p build
    ${CXX:-c++} $FLAGS -o build/sdr_pro $APP $UI -lpthread
    ;;
test)
    mkdir -p build
    ${CXX:-c++} $FLAGS -fsyntax-only -Isrc $UI
    mkdir -p build
    ${CXX:-c++} $FLAGS -Isrc -o build/tests tests/test_main.cpp $APP -lpthread
    cd build && ./tests
    ;;
device)
    rm -rf out
    mkdir -p out/bin out/share
    ${CROSS_CXX:-aarch64-linux-gnu-g++} $FLAGS -mcpu=cortex-a53 -static -s -o out/bin/sdr_pro $APP $UI -Wl,--whole-archive -lpthread -Wl,--no-whole-archive
    cp assets/icon.png out/share/icon.png
    ;;
*) echo "usage: $0 [native|test]" >&2; exit 2 ;;
esac
