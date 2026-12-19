#!/bin/sh
# Builds the app into out/, which spkg packs into a .spkg.
# Paths in out/ must match "entrypoint" and "icon" in spkg.json.
# The app is Python 3 with the standard library only, so building is copying.
set -eu
rm -rf out
mkdir -p out/bin out/assets
cp src/app.py out/bin/app
chmod 755 out/bin/app
cp assets/icon.png out/assets/icon.png
