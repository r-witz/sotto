#!/usr/bin/env bash
# Builds Sotto for the system it runs on, and puts everything that belongs to it into one folder: out/sotto-VERSION-SYSTEM.
#
#   Linux    copy its folders bin, lib and share into /usr/local or ~/.local. A release is built on an old system: tools/linux.Containerfile
#   macOS    Sotto.app, not signed yet
#   Windows  sotto.exe with its library, in Git Bash. On Linux: tools/package.sh windows, see docs/windows.md
#
# FFmpeg must be there: ../backend/tools/ffmpeg.sh builds it once. CARGO can name another program for the build.
set -euo pipefail
cd "$(dirname "$0")/.."

version=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
target=${CARGO_TARGET_DIR:-target}
icons=assets/shared/app-icon
case "${1:-$(uname -s)}" in
windows) system=windows-x86_64 program=sotto.exe library=aeffmpeg.dll target=$target/x86_64-pc-windows-gnu CARGO=tools/windows/cargo ;;
Linux) system=linux-$(uname -m) program=sotto library=libaeffmpeg.so ;;
Darwin) system=macos-$(uname -m) program=sotto library=libaeffmpeg.dylib ;;
MINGW* | MSYS* | CYGWIN*) system=windows-x86_64 program=sotto.exe library=aeffmpeg.dll ;;
*) echo "This system is not known: ${1:-$(uname -s)}" >&2 && exit 1 ;;
esac
out=out/sotto-$version-$system

# Programs contain the paths of their sources, for messages about crashes. Those of this computer are nobody's business.
export RUSTFLAGS="${RUSTFLAGS:-} --remap-path-prefix=$HOME=. --remap-path-prefix=$(cd .. && pwd)=."
${CARGO:-cargo} build --release

rm -rf "$out"
case $system in
linux-*)
    mkdir -p "$out"/{bin,lib/sotto,share/applications,share/metainfo,share/doc/sotto}
    papers=$out/share/doc/sotto triple=$(uname -m)-unknown-linux-gnu
    cp "$target/release/$program" "$target/release/$library" "$out/lib/sotto"
    # The program finds its library next to itself, also through this link.
    ln -s ../lib/sotto/sotto "$out/bin/sotto"
    cp packaging/linux/org.sotto.Sotto.desktop "$out/share/applications"
    cp packaging/linux/org.sotto.Sotto.metainfo.xml "$out/share/metainfo"
    for size in 256x256 512x512; do
        mkdir -p "$out/share/icons/hicolor/$size/apps"
        cp "$icons/linux/hicolor/$size/apps/sotto.png" "$out/share/icons/hicolor/$size/apps/org.sotto.Sotto.png"
    done
    ;;
macos-*)
    app=$out/Sotto.app/Contents papers=$out triple=$(uname -m)-apple-darwin
    mkdir -p "$app"/{MacOS,Frameworks,Resources}
    cp "$target/release/$program" "$app/MacOS"
    cp "$target/release/$library" "$app/Frameworks"
    cp "$icons/macos/Sotto.icns" "$app/Resources"
    sed "s/VERSION/$version/" packaging/macos/Info.plist >"$app/Info.plist"
    ;;
windows-*)
    mkdir -p "$out"
    papers=$out triple=x86_64-pc-windows-gnu
    cp "$target/release/$program" "$target/release/$library" packaging/windows/*.{txt,cmd} "$out"
    ;;
esac
cp ../LICENSE "$papers/LICENSE.txt"
CARGO=cargo tools/licences.py $triple >"$papers/THIRD-PARTY.txt"
if [ $program = sotto.exe ]; then sed -i 's/\r*$/\r/' "$out"/*.txt "$out"/*.cmd; fi

if found=$(grep -rlaF -e "$HOME" -e "$(id -un)" "$out"); then
    echo "These files contain the name or the home folder of the user, so they must not be published:" >&2
    echo "$found" >&2
    exit 1
fi
du -sh "$out"
