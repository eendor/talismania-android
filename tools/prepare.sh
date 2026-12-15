#!/bin/sh
# Lift one game's exe to C and generate its tables. Usage: tools/prepare.sh <id> <ExeBaseName>
set -e
id=$1; exe=$2
root=$(cd "$(dirname "$0")/.." && pwd)
w="$root/work/$id"
export PYTHONDONTWRITEBYTECODE=1
python "$root/recomp/gen_entrypoints.py" "$w/game.json" "$w/$exe.exe" "$w/entrypoints.json" > "$w/lift.log"
rm -rf "$w/src"
python "$root/recomp/recompile.py" "$w/game.json" "$w/$exe.exe" --entries "$w/entrypoints.json" \
    --text-hooks "$w/text_hooks.json" --skip-hooks "$w/skip_hooks.json" --out "$w/src" --report "$w/coverage.json" --shard-bytes "${SHARD_BYTES:-400000}" >> "$w/lift.log"
python "$root/recomp/gen_nls.py" "$w/src/recomp_nls_data.c" > /dev/null
python "$root/recomp/gen_dispatch.py" "$w/game.json" "$w/src" --entries "$w/src/emitted_entries.json" > /dev/null
python "$root/recomp/gen_imports.py" "$w/game.json" "$w/src" --guest-module "$exe" --guest-module "$exe.exe" > /dev/null
python "$root/recomp/gen_modules.py" "$w/src" --exe "$w/game.json" --exe-file "$w/$exe.exe" > /dev/null
echo "$id: $(ls "$w"/src/*.c | wc -l) C files, $(grep -m1 'lifted  ' "$w/lift.log" | tr -s ' ')"
