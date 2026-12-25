#!/bin/sh
# Builds SDR Pro.
#   ./build.sh          the app for the Cardputer into out/ (needs aarch64-linux-gnu-g++; SPKG runs this)
#   ./build.sh native   build/sdr_pro for this computer, with a simulated receiver
#   ./build.sh test     builds and runs the tests on this computer
set -eu
cd "$(dirname "$0")"
FLAGS="-std=c++17 -O3 -ffast-math -Wall -Wextra"
APP="src/analysis.cpp src/calibrate.cpp src/decode.cpp src/sstv.cpp src/stations.cpp src/stats.cpp src/dmr.cpp src/dmr_voice.cpp src/radio_ids.cpp src/sound.cpp src/audio.cpp src/bandplan.cpp src/cleaner.cpp src/cliplog.cpp src/data_sim.cpp src/deep.cpp src/dsp.cpp src/fdma.cpp src/friends.cpp src/engine.cpp src/geo.cpp src/gfx.cpp src/history.cpp src/json.cpp src/lessons.cpp src/listen.cpp src/meteor.cpp src/morse.cpp src/msglog.cpp src/pagers.cpp src/pairs.cpp src/samples.cpp src/scenes.cpp src/shell.cpp src/ships.cpp src/sensors.cpp src/sondes.cpp src/source_sim.cpp src/source_v4l2.cpp src/store.cpp src/streets.cpp src/tetra.cpp src/tetra_phy.cpp src/tetra_sim.cpp src/tetra_voice.cpp src/wanted.cpp"
# mbelib, the AMBE+2 speech decoder, is C (ISC licence; see src/mbelib/COPYRIGHT).
MBE="src/mbelib/mbelib.c src/mbelib/ambe3600x2450.c src/mbelib/ecc.c"
# meteor_demod and meteor_decode, for weather satellite pictures, are C too (MIT; see src/meteor).
SAT="$(find src/meteor -name '*.c' | sort | tr '\n' ' ')"
SATINC="-Isrc/meteor -Isrc/meteor/decode"
for d in correlator deinterleave diffcode ecc jpeg math parser protocol; do SATINC="$SATINC -Isrc/meteor/decode/$d"; done
CFLAGS="-O2 -w -DNDEBUG"
# Compiles the C libraries into $2 with the compiler $1 and any further flags.
c_libs() {
    cc=$1 dir=$2
    shift 2
    mkdir -p "$dir"
    for f in $MBE; do $cc $CFLAGS "$@" -c -o "$dir/$(basename $f .c).o" $f; done
    for f in $SAT; do
        # The two meteor libraries each have a utils.h of their own.
        case $f in src/meteor/demod/*) inc="-Isrc/meteor/demod -Isrc/meteor/demod/dsp" ;; *) inc="$SATINC" ;; esac
        $cc -std=gnu99 $CFLAGS "$@" $inc -c -o "$dir/sat_$(echo $f | sed 's|src/meteor/||; s|/|_|g; s|\.c$||').o" $f
    done
}
UI="src/main.cpp src/ui.cpp src/past_ui.cpp src/stats_ui.cpp src/faces.cpp src/data_faces.cpp src/logs.cpp src/learn.cpp src/morse_ui.cpp src/pair_ui.cpp src/map_ui.cpp src/places_ui.cpp src/welcome.cpp src/platform.cpp src/keep_awake.cpp src/scan_ui.cpp src/saved_ui.cpp src/deep_ui.cpp src/friends_ui.cpp"
# RNNoise, for the voice cleaner. Plain C, so it is compiled on its own: noise COMPILER FLAGS...
NOISE=""
noise() {
    mkdir -p build/noise
    for f in celt_lpc denoise kiss_fft pitch rnn rnn_data; do
        "$@" -O3 -c "third_party/rnnoise/$f.c" -o "build/noise/$f.o"
        NOISE="$NOISE build/noise/$f.o"
    done
}
case "${1:-device}" in
native)
    c_libs ${CC:-cc} build/mbe
    noise "${CC:-cc}"
    ${CXX:-c++} $FLAGS -o build/sdr_pro $APP $UI build/mbe/*.o $NOISE -lpthread
    ;;
test)
    mkdir -p build
    ${CXX:-c++} $FLAGS -fsyntax-only -Isrc $UI
    c_libs ${CC:-cc} build/mbe
    noise "${CC:-cc}"
    ${CXX:-c++} $FLAGS -Isrc -o build/tests tests/test_main.cpp $APP build/mbe/*.o $NOISE -lpthread
    cd build && ./tests
    ;;
device)
    rm -rf out
    mkdir -p out/bin out/share out/mbe
    c_libs ${CROSS_CC:-aarch64-linux-gnu-gcc} out/mbe -mcpu=cortex-a53
    noise "${CROSS_CC:-aarch64-linux-gnu-gcc}" -mcpu=cortex-a53
    ${CROSS_CXX:-aarch64-linux-gnu-g++} $FLAGS -mcpu=cortex-a53 -static -s -o out/bin/sdr_pro $APP $UI out/mbe/*.o $NOISE -Wl,--whole-archive -lpthread -Wl,--no-whole-archive
    rm -rf out/mbe
    cp assets/icon.png out/share/icon.png
    cp assets/map/*.bin out/share/
    sh tools/dmr_ids.sh out/share/dmrids.txt
    ;;
*) echo "usage: $0 [native|test]" >&2; exit 2 ;;
esac
