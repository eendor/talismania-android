#!/bin/sh
# Feed orphan code addresses back into IDA until none remain, then lift.
set -e
id=$1; exe=$2
root=$(cd "$(dirname "$0")/.." && pwd); w="$root/work/$id"
export PYTHONDONTWRITEBYTECODE=1
for round in 1 2 3 4; do
    python -I - "$w" <<'PY'
import json, sys, pathlib
w = pathlib.Path(sys.argv[1]); kept = w / 'extra_functions.json'
found = {'orphans': [], 'branch_orphans': []}
for path in (kept, w / 'entrypoints.json'):
    if path.is_file():
        d = json.loads(path.read_text())
        found['orphans'] += d.get('orphans', []); found['branch_orphans'] += d.get('branch_orphans', [])
found['orphans'] = sorted(set(found['orphans']))
found['branch_orphans'] = sorted(map(list, set(map(tuple, found['branch_orphans']))))
kept.write_text(json.dumps(found))
PY
    python -I "$root/tools/recomp_export.py" "$w/$exe.exe.i64" "$w/game.json" --pe "$w/$exe.exe" --add-functions "$w/extra_functions.json" > "$w/export.log" 2>&1
    python "$root/recomp/gen_entrypoints.py" "$w/game.json" "$w/$exe.exe" "$w/entrypoints.json" > "$w/ep.log"
    n=$(python -I -c "import json,sys;d=json.load(open(sys.argv[1]));print(len(d['orphans'])+len(d['branch_orphans']))" "$w/entrypoints.json")
    echo "$id round $round: $n orphans left"
    [ "$n" = 0 ] && break
done
"$root/tools/prepare.sh" "$id" "$exe"
