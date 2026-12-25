#!/bin/bash
# Builds FFmpeg and the audio engine for Macs and iPhones, and tests them on this Mac. Needs only Xcode.
#
# This script has NEVER RUN on a Mac. It was tried on Linux, with stand-ins for Apple's tools; see ports/README.md.
#
# usage: ports/apple/build.sh [OUT_DIR [CORPUS]]
#   OUT_DIR   (zig-out/apple) receives
#               mac/                   libae.dylib, libaeffmpeg.dylib and libae.a for both kinds of Mac
#               ae.xcframework         the engine, to be linked into an iPhone app
#               aeffmpeg.xcframework   FFmpeg. Choose "Embed & Sign": the LGPL wants it to stay a library of its own
#   CORPUS    the folder that tests/audio.sh and ports/test.sh used on Linux, copied to the Mac. Without it nothing is tested.
set -e
[ "$(uname)" = Darwin ] || { echo "this needs a Mac with Xcode"; exit 2; }
cd "$(dirname "$0")/../.."; mkdir -p "${1:-zig-out/apple}"; out=$(cd "${1:-zig-out/apple}" && pwd); rm -rf "$out"/*.xcframework "$out/mac" "$out/frameworks"
for t in macos-aarch64 macos-x86_64 ios-aarch64 ios-sim-aarch64; do tools/ffmpeg.sh $t; ports/build.sh $t "$out/$t"; done

mkdir -p "$out/mac/lib"; cp -R "$out/macos-aarch64/include" "$out/mac/"
for f in libae.a libae.dylib libaeffmpeg.dylib; do xcrun lipo -create "$out/macos-aarch64/lib/$f" "$out/macos-x86_64/lib/$f" -output "$out/mac/lib/$f"; done
codesign --force --sign - "$out"/mac/lib/*.dylib # an ad-hoc signature, which Macs with Apple's processors require. An app signs them again

ff=(); ae=()
for t in ios-aarch64 ios-sim-aarch64; do # iOS loads a shared library only from a framework
    d=$out/frameworks/$t/aeffmpeg.framework; mkdir -p "$d"; cp "$out/$t/lib/libaeffmpeg.dylib" "$d/aeffmpeg"
    xcrun install_name_tool -id @rpath/aeffmpeg.framework/aeffmpeg "$d/aeffmpeg"
    case $t in *sim*) platform=iPhoneSimulator;; *) platform=iPhoneOS;; esac
    cat > "$d/Info.plist" << E
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>aeffmpeg</string>
<key>CFBundleIdentifier</key><string>org.ffmpeg.aeffmpeg</string>
<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
<key>CFBundleName</key><string>aeffmpeg</string>
<key>CFBundlePackageType</key><string>FMWK</string>
<key>CFBundleShortVersionString</key><string>9.1</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleSupportedPlatforms</key><array><string>$platform</string></array>
<key>MinimumOSVersion</key><string>13.0</string>
</dict></plist>
E
    codesign --force --sign - "$d"
    ff+=(-framework "$d"); ae+=(-library "$out/$t/lib/libae.a" -headers "$out/$t/include")
done
xcodebuild -create-xcframework "${ff[@]}" -output "$out/aeffmpeg.xcframework"
xcodebuild -create-xcframework "${ae[@]}" -output "$out/ae.xcframework"
echo "built: $out"; [ -n "$2" ] || { echo "not tested: give CORPUS as well"; exit 0; }
# A Mac with Apple's processor runs the Intel build through Rosetta.
bad=0; for t in macos-aarch64 macos-x86_64; do arch -$(echo ${t#macos-} | sed s/aarch64/arm64/) true 2> /dev/null && { ports/test.sh $t "$2" || bad=1; } || echo "$t: this Mac cannot run it"; done
exit $bad
