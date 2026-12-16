#!/bin/bash
# Package one game into a signed APK with arm64-v8a and armeabi-v7a libraries.
#   tools/package.sh <id>     (expects work/libs/out/<id>/lib/<abi>/libgame.so)
set -euo pipefail
id=$1
root=$(cd "$(dirname "$0")/.." && pwd)
games=$(cd "$root/.." && pwd)
SDK=${ANDROID_HOME:-D:/Programs/android-sdk}
BT="$SDK/build-tools/35.0.0"
JAVA=${JAVA_HOME:-D:/Programs/Java/jdk-21}

case $id in
  aa2)        dir="Amazing Adventures Around the World"; exe=AmazingAdventures2.exe
              label="Amazing Adventures Around the World"; pkg=org.popcap.amazingadventures.recomp
              icon="$games/$dir/drm/game.jpg"
              skip='^(AmazingAdventures2\.exe|bass\.dll|drmss\.jpg|drm/.*)$' ;;
  pizza)      dir="Pizza Frenzy"; exe=PizzaFrenzy.exe; label="Pizza Frenzy"; pkg=org.popcap.pizzafrenzy.recomp
              icon="$games/$dir/splash/splashBg.jpg"
              skip='^(PizzaFrenzy\.exe|Flash\.ocx|drm\.swf|drm\.xml|drmss\.jpg)$' ;;
  talismania) dir="Talismania Deluxe"; exe=Talismania.exe; label="Talismania Deluxe"; pkg=org.popcap.talismania.recomp
              icon="$games/$dir/splash/splashBg.jpg"
              skip='^(Talismania\.exe|bass\.dll|Flash\.ocx|drm\.swf|drm\.xml|drmss\.jpg|instscript\.vdf)$' ;;
  *) echo "unknown game $id"; exit 1 ;;
esac

# Game data: $GAME_DATA, else game/<folder> in this checkout (from the build
# inputs zip), else the folder next to the checkout.
src=${GAME_DATA:-}
if [ -z "$src" ]; then
    if [ -d "$root/game/$dir" ]; then src="$root/game/$dir"; else src="$games/$dir"; fi
fi
icon=${icon/"$games/$dir"/"$src"}

out="$root/work/$id/apk"
rm -rf "$out"; mkdir -p "$out/assets/game" "$out/res/mipmap-xxxhdpi"
for abi in arm64-v8a armeabi-v7a; do
    lib="$root/out/$id/lib/$abi/libgame.so"
    [ -s "$lib" ] || { echo "missing $lib"; exit 1; }
    mkdir -p "$out/lib/$abi"; cp "$lib" "$out/lib/$abi/"
done

# Game data: everything except the DRM wrapper and Windows-only binaries,
# plus the unwrapped game executable.
( cd "$src" && find . -type f | sed 's#^\./##' ) | grep -Ev "$skip" > "$out/list.txt"
while IFS= read -r f; do
    mkdir -p "$out/assets/game/$(dirname "$f")"; cp "$src/$f" "$out/assets/game/$f"
done < "$out/list.txt"
cp "$root/work/$id/$exe" "$out/assets/game/$exe"
{ cat "$out/list.txt"; echo "$exe"; } > "$out/assets/files.txt"

# Launcher icon cropped from the game's own art.
python -I -c "
from PIL import Image; import sys
im = Image.open(sys.argv[1]).convert('RGB'); w, h = im.size; s = min(w, h)
im.crop(((w - s) // 2, (h - s) // 2, (w + s) // 2, (h + s) // 2)).resize((192, 192), Image.LANCZOS).save(sys.argv[2])
" "$icon" "$out/res/mipmap-xxxhdpi/ic_launcher.png"

sed -e "s/org.zuma.deluxe.recomp/$pkg/" -e "s/android:label=\"Zuma Deluxe\"/android:label=\"$label\"/" \
    -e 's/android:value="zuma"/android:value="game"/' -e "s/android:versionName=\"0.1.2\"/android:versionName=\"${VERSION_NAME:-1.0.1}\"/" \
    -e "s/android:versionCode=\"3\"/android:versionCode=\"${VERSION_CODE:-2}\"/" \
    "$root/android/AndroidManifest.xml" > "$out/AndroidManifest.xml"

"$BT/aapt2.exe" compile --dir "$out/res" -o "$out/res.zip"
"$BT/aapt2.exe" link "$out/res.zip" -o "$out/unaligned.apk" --manifest "$out/AndroidManifest.xml" \
    -I "$SDK/platforms/android-35/android.jar"
( cd "$out" && "$JAVA/bin/jar.exe" uf unaligned.apk lib && "$JAVA/bin/jar.exe" --update --no-compress --file unaligned.apk assets )
"$BT/zipalign.exe" -f -P 16 4 "$out/unaligned.apk" "$out/aligned.apk"
ks="$USERPROFILE/.android/debug.keystore"
[ -f "$ks" ] || "$JAVA/bin/keytool.exe" -genkeypair -keystore "$ks" -storepass android -keypass android \
    -alias androiddebugkey -keyalg RSA -validity 10000 -dname 'CN=Android Debug,O=Android,C=US'
name=$(echo "$label" | tr -d ' ')
apk="$root/$name-arm.apk"
cmd //c "$BT\\apksigner.bat" sign --ks "$ks" --ks-pass pass:android --out "$(cygpath -w "$apk")" "$(cygpath -w "$out/aligned.apk")"
echo "built $apk ($(du -h "$apk" | cut -f1))"
