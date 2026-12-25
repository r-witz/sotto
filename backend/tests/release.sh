#!/bin/bash
# Builds the release files for every platform twice, from two folders with different names, and checks them. No file may
# name a folder of this computer or its user, and both builds must give the same bytes.
# usage: tests/release.sh WORK [TARGET...]
# The files are left in WORK/TARGET. ANDROID_NDK_HOME: needed for Android. OPTIONS="-Doptimize=small". JOBS=4.
set -e
here=$(cd "$(dirname "$0")/.." && pwd); mkdir -p "$1"; work=$(cd "$1" && pwd); shift
[ $# -gt 0 ] || set -- x86_64-linux-gnu aarch64-linux-gnu x86_64-windows-gnu aarch64-macos x86_64-macos aarch64-linux-android.29 x86_64-linux-android.29 arm-linux-androideabi.29 wasm
one=$work/a-folder two=$work/another-folder-with-a-longer-name; rm -rf "$one" "$two"
mkdir -p "$one/vendor/ffmpeg"
cp -r "$here/src" "$here/include" "$here/tools" "$here/build.zig" "$here/build.zig.zon" "$one"
cp -r "$here/vendor/miniaudio" "$here/vendor/wuffs" "$one/vendor"; cp -r "$here/vendor/ffmpeg/out" "$here/vendor/ffmpeg/functions.txt" "$one/vendor/ffmpeg"
cp -r "$one" "$two"
bad=0
build() { # folder of the project, target, where to
    local what=(-Dtarget="$2"); [ "$2" != wasm ] || what=(wasm)
    rm -rf "$3"; (cd "$1" && zig build -j"${JOBS:-4}" --cache-dir "$3.cache" --prefix "$3" "${what[@]}" $OPTIONS); local good=$?; rm -rf "$3.cache"; return $good
}
for target in "$@"; do
    build "$one" "$target" "$work/$target" && build "$two" "$target" "$two.out" || { echo "$target: not built"; bad=1; continue; }
    while read -r f; do
        # These two paths are allowed: they belong to the API of Jellyfin.
        named=$(strings -a "$work/$target/$f" | grep -iE "$(id -un)|$work|/home/|/Users/" | grep -vxE '/Users/Authenticate(ByName|WithQuickConnect)' | sort | uniq -c | sort -rn | head -3 || true)
        [ -z "$named" ] || { echo "$target/$f names a folder of this computer or its user:"; echo "$named"; bad=1; }
        cmp -s "$work/$target/$f" "$two.out/$f" || { echo "$target/$f: another folder gives $(cmp -l "$work/$target/$f" "$two.out/$f" 2>/dev/null | wc -l) other bytes"; bad=1; }
    done < <(cd "$work/$target" && find . -type f | sort)
    echo "$target: $(cd "$work/$target" && find . -type f -name '*sotto*' ! -name '*.h' -printf '%f %s  ')"
done
rm -rf "$one" "$two" "$two.out"
[ $bad = 0 ] && echo "all clean, all the same twice"
exit $bad
