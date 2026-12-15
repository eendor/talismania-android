#!/bin/bash
# Builds Talismania Deluxe for Android: lifts the game's x86 code to C, compiles it for
# arm64-v8a and armeabi-v7a with the NDK, and packages a signed APK.
set -euo pipefail
cd "$(dirname "$0")"
[ -f work/talismania/game.json ] || { echo "Extract the build inputs zip into this folder first (see README)."; exit 1; }
sh tools/prepare.sh talismania Talismania
OBJ=${OBJ:-$PWD/work/obj} NDK=${NDK:-${ANDROID_NDK_HOME:?set ANDROID_NDK_HOME to NDK r28c}} \
    bash tools/colab_build.sh . talismania
bash tools/package.sh talismania
