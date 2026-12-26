#!/usr/bin/env bash
# Builds the web app and puts it into one file with all that somebody needs to serve it: out/sotto-VERSION-web.zip.
set -euo pipefail
cd "$(dirname "$0")/.."
version=$(node -p "require('./package.json').version")
name=sotto-$version-web
npm run build
rm -rf "out/$name" "out/$name.zip"
mkdir -p "out/$name"
cp -r dist tools/serve.ts "out/$name"
cp ../LICENSE "out/$name/LICENSE.txt"
cat >"out/$name/README.txt" <<'END'
Sotto for the web

To try it on this computer, with Node 24 or newer:

    node serve.ts 4173 dist

and open http://localhost:4173/. For other devices, put the folder dist on a web server that

- uses HTTPS,
- sends "Cross-Origin-Opener-Policy: same-origin" and "Cross-Origin-Embedder-Policy: require-corp" with every file except worker.js,
- answers addresses without a file, such as /album/12, with index.html.

serve.ts shows all of it in a few lines. The library stays in the browser: your web server never sees your music.

Source and help: https://github.com/r-witz/sotto
Licences: LICENSE.txt (Sotto) and THIRD-PARTY.txt (parts by others)
END
{
    echo "Sotto contains these parts by others. Each belongs to its authors."
    echo "FFmpeg 9.1, with small changes, is the file aeffmpeg.wasm. Its archive, our changes and the way to build it:"
    echo "https://github.com/r-witz/sotto/tree/main/backend/vendor"
    part() { printf '\n%s\n%s\n%s\n\n' "$1" "$(printf '=%.0s' {1..80})" "$(cat "$2")"; }
    part "FFmpeg (LGPL 2.1 or later)" ../backend/vendor/ffmpeg/COPYING.LGPLv2.1
    part "Opus, inside FFmpeg's file" ../backend/vendor/ffmpeg/COPYING.opus
    part "miniaudio" ../backend/vendor/miniaudio/LICENSE
    part "Wuffs" ../backend/vendor/wuffs/LICENSE
    part "Svelte" node_modules/svelte/LICENSE.md
    part "The typeface Inter, modified" ../design/shared/fonts/LICENSE.txt
} >"out/$name/THIRD-PARTY.txt"
if grep -rlaF -e "$HOME" -e "$(id -un)" "out/$name"; then echo "These files contain the name or the home folder of the user." >&2 && exit 1; fi
(cd out && zip -qr9 "$name.zip" "$name")
ls -l "out/$name.zip"
