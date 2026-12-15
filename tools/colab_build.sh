#!/bin/bash
# Runs on the Colab VM. Compiles the recompiled games for Android with every
# core available and writes out/<game>/lib/<abi>/libgame.so.
#
#   bash colab_build.sh <bundle-dir> [game ...]
#
# The bundle holds recomp/runtime, android/main.c, third_party/libopenmpt-*,
# gen/zvk_shaders.h and work/<game>/src for each game.
set -euo pipefail
B=$(cd "$1" && pwd); shift
GAMES=("$@"); [ ${#GAMES[@]} -gt 0 ] || GAMES=(aa2 pizza talismania)
ABIS=(${ABIS:-arm64-v8a armeabi-v7a})
JOBS=$(nproc)
NDK=${NDK:-/content/android-ndk-r28c}
HOST=linux-x86_64; EXE=
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) HOST=windows-x86_64; EXE=.exe;; esac

if [ ! -x "$NDK/toolchains/llvm/prebuilt/$HOST/bin/clang$EXE" ]; then
    echo "fetching NDK r28c"
    curl -sSL -o /content/ndk.zip https://dl.google.com/android/repository/android-ndk-r28c-linux.zip
    unzip -q -o /content/ndk.zip -d /content
    rm /content/ndk.zip
fi
BIN=$NDK/toolchains/llvm/prebuilt/$HOST/bin
GLUE=$NDK/sources/android/native_app_glue
MPT=$(ls -d "$B"/third_party/libopenmpt-*+release | head -1)

declare -A TARGET=([arm64-v8a]=aarch64-linux-android26 [armeabi-v7a]=armv7a-linux-androideabi26)
# Armv7: Thumb-2 with NEON; NEON is mandatory on every armeabi-v7a Android device
# that can run Vulkan, which these builds already require.
declare -A ABIFLAGS=([arm64-v8a]="" [armeabi-v7a]="-mfpu=neon -mfloat-abi=softfp -mthumb")
declare -A DEFS=(
  [aa2]="-DGAME_ROOT_FOLDER=\"AmazingAdventures2\" -DGAME_EXE_NAME=\"AmazingAdventures2.exe\""
  [pizza]="-DGAME_ROOT_FOLDER=\"PizzaFrenzy\" -DGAME_EXE_NAME=\"PizzaFrenzy.exe\""
  [talismania]="-DGAME_ROOT_FOLDER=\"Talismania\" -DGAME_EXE_NAME=\"Talismania.exe\""
)

OBJ=${OBJ:-/content/obj}
HDR=$(ls -t "$B"/recomp/runtime/*.h | head -1)
mkdir -p "$OBJ" "$B/out"
JOBFILE=$(mktemp)

# One line per compile: "<output.o> <compiler> <flags...> -c <source>"
for abi in "${ABIS[@]}"; do
    T=${TARGET[$abi]}; AF=${ABIFLAGS[$abi]}
    common="--target=$T -fPIC -ffunction-sections -fdata-sections $AF"
    cxx="$common -O2 -std=c++17 -w -DLIBOPENMPT_BUILD -DMPT_WITH_MINIMP3 -DMPT_WITH_STBVORBIS -DMPT_WITH_ZLIB -I$MPT -I$MPT/src -I$MPT/common -I$MPT/include"
    mkdir -p "$OBJ/$abi/mpt"
    for f in "$MPT"/common/*.cpp "$MPT"/sounddsp/*.cpp "$MPT"/soundlib/*.cpp "$MPT"/soundlib/plugins/*.cpp \
             "$MPT"/soundlib/plugins/dmo/*.cpp "$MPT"/libopenmpt/*.cpp; do
        o="$OBJ/$abi/mpt/$(basename "${f%.cpp}").o"
        [ -s "$o" ] && [ "$o" -nt "$f" ] || echo "$o $BIN/clang++$EXE $cxx -c $f"
    done
    for g in "${GAMES[@]}"; do
        S="$B/work/$g/src"
        cf="$common -O2 -fno-strict-aliasing -fwrapv -w -DGAME_GENERIC=1 -DGAME_WIDTH=800 -DGAME_HEIGHT=600 ${DEFS[$g]} -I$S -I$B/recomp/runtime -I$B/gen -I$MPT -I$MPT/include/stb_vorbis -I$GLUE"
        mkdir -p "$OBJ/$abi/$g"
        for f in "$S"/*.c "$B"/recomp/runtime/*.c "$B/android/main.c" "$GLUE/android_native_app_glue.c" \
                 "$MPT/include/stb_vorbis/stb_vorbis.c" "$MPT/include/minimp3/minimp3.c"; do
            n=$(basename "${f%.c}")
            case "$f" in "$S"/*) n="g_$n";; esac
            o="$OBJ/$abi/$g/$n.o"
            # Runtime sources also depend on the runtime headers.
            dep=$f; case "$f" in "$S"/*) ;; *) [ "$HDR" -nt "$f" ] && dep=$HDR;; esac
            [ -s "$o" ] && [ "$o" -nt "$dep" ] || echo "$o $BIN/clang$EXE $cf -c $f"
        done
    done
done > "$JOBFILE"

total=$(wc -l < "$JOBFILE")
echo "compiling $total units on $JOBS cores for ${ABIS[*]} / ${GAMES[*]}"
start=$(date +%s)
# Largest sources first so the long poles start early.
awk '{print $NF" "$0}' "$JOBFILE" | while read -r src rest; do echo "$(stat -c %s "$src") $rest"; done \
    | sort -rn | cut -d' ' -f2- > "$JOBFILE.sorted"
cat "$JOBFILE.sorted" | xargs -P "$JOBS" -d '\n' -n 1 sh -c '
    set -- $0
    out=$1; shift
    if ! "$@" -o "$out.tmp" 2> "$out.log"; then echo "FAILED: $out"; head -20 "$out.log"; exit 255; fi
    mv "$out.tmp" "$out"; rm -f "$out.log"' || { echo "compile failed"; exit 1; }
echo "compiled in $(( $(date +%s) - start )) s"

for abi in "${ABIS[@]}"; do
    T=${TARGET[$abi]}
    for g in "${GAMES[@]}"; do
        out="$B/out/$g/lib/$abi"; mkdir -p "$out"
        printf '"%s"\n' "$OBJ/$abi/$g"/*.o "$OBJ/$abi/mpt"/*.o > "$OBJ/$abi/$g.rsp"
        "$BIN/clang++$EXE" --target=$T -shared -static-libstdc++ -Wl,--gc-sections -Wl,-Bsymbolic-functions \
            -Wl,--no-undefined -Wl,-z,max-page-size=16384 -u zuma_create \
            "@$OBJ/$abi/$g.rsp" -o "$out/libgame.so" \
            -landroid -llog -lvulkan -laaudio -lOpenSLES -lz -lm -ldl
        "$BIN/llvm-strip$EXE" --strip-unneeded "$out/libgame.so"
        echo "linked $g/$abi: $(du -h "$out/libgame.so" | cut -f1)"
    done
done
echo "done: $B/out"
