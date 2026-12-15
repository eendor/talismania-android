#!/bin/bash
# devtest.sh <id> [wait-seconds] : install, launch, log + screenshots, tap test.
id=$1; wait=${2:-25}
ADB="${ANDROID_HOME:+$ANDROID_HOME/platform-tools/}adb${ADB_SERIAL:+ -s $ADB_SERIAL}"
root=$(cd "$(dirname "$0")/.." && pwd); out="$root/work/test/$id"; mkdir -p "$out"
case $id in aa2) pkg=org.popcap.amazingadventures.recomp; apk=AmazingAdventuresAroundtheWorld;;
  pizza) pkg=org.popcap.pizzafrenzy.recomp; apk=PizzaFrenzy;;
  talismania) pkg=org.popcap.talismania.recomp; apk=TalismaniaDeluxe;; esac
$ADB install -r "$root/$apk-arm.apk" | tail -1
$ADB shell am force-stop $pkg; $ADB logcat -c
$ADB shell am start -n $pkg/android.app.NativeActivity > /dev/null
sleep "$wait"
$ADB exec-out screencap -p > "$out/1.png"
# Tap the centre of the screen (landscape), then again after a pause.
size=$($ADB shell wm size | grep -o '[0-9]*x[0-9]*' | tail -1); w=${size%x*}; h=${size#*x}
[ "$w" -lt "$h" ] && { t=$w; w=$h; h=$t; }
$ADB shell input tap $((w/2)) $((h/2)); sleep 4
$ADB exec-out screencap -p > "$out/2.png"
$ADB logcat -d -v brief | grep -E "^(I|E|W|F)/(game|recomp|bass|DEBUG|libc)" > "$out/log.txt"
alive=$($ADB shell pidof $pkg)
echo "$id: process ${alive:-DEAD}; log $(wc -l < "$out/log.txt") lines"
grep -E "stopped:|game ended|unresolved|Fatal|SIGSEGV|missing import" "$out/log.txt" | head -5
