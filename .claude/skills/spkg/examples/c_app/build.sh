#!/bin/sh
# Builds the app into out/, which spkg packs into a .spkg.
# Needs the arm64 cross compiler (the Portal's build image has it). Without it on this
# computer, build on the Portal instead.
set -eu
rm -rf out
mkdir -p out/bin out/assets
aarch64-linux-gnu-gcc -O2 -static -Wall -o out/bin/app src/main.c
cp assets/icon.png out/assets/icon.png
