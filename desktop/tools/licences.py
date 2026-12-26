#!/usr/bin/env python3
"""Writes the licences of everything by others that is inside the app: tools/licences.py TARGET > THIRD-PARTY.txt

TARGET is that of Rust, such as x86_64-unknown-linux-gnu. The same text of several crates is written once."""
import json, os, pathlib, subprocess, sys

here = pathlib.Path(__file__).resolve().parent.parent
backend = here / '../backend/vendor'
meta = json.loads(subprocess.check_output(
    [os.environ.get('CARGO', 'cargo'), 'metadata', '--format-version=1', '--locked', '--filter-platform', sys.argv[1]], cwd=here))
nodes = {node['id']: node for node in meta['resolve']['nodes']}
packages = {package['id']: package for package in meta['packages']}

# What the app contains: everything it depends on, but not what only the build or the tests need.
inside, open_ = set(), [meta['resolve']['root']]
while open_:
    one = open_.pop()
    if one in inside:
        continue
    inside.add(one)
    open_ += [dep['pkg'] for dep in nodes[one]['deps'] if any(kind['kind'] is None for kind in dep['dep_kinds'])]

print("""Sotto contains these parts by others. Each belongs to its authors.

FFmpeg 9.1, with small changes, is a library of its own next to the program (aeffmpeg), under the LGPL 2.1 or later. You may replace it.
Its archive, our changes and the way to build it: https://github.com/r-witz/sotto/tree/main/backend/vendor
""")


def part(title, text):
    print('=' * 100, title, '=' * 100, text.strip(), '', sep='\n')


part('FFmpeg', (backend / 'ffmpeg/COPYING.LGPLv2.1').read_text())
part('Opus, inside the library of FFmpeg', (backend / 'ffmpeg/COPYING.opus').read_text())
part('miniaudio', (backend / 'miniaudio/LICENSE').read_text())
part('Wuffs', (backend / 'wuffs/LICENSE').read_text())
part('The typeface Inter, modified', (here / 'assets/shared/fonts/LICENSE.txt').read_text())

texts, without = {}, []
for package in sorted((packages[one] for one in inside), key=lambda package: package['name']):
    name = f"{package['name']} {package['version']} ({package['license'] or 'see its text'})"
    if package['name'] in ('sotto', 'sotto-desktop'):
        continue
    folder = pathlib.Path(package['manifest_path']).parent
    found = [path for path in sorted(folder.iterdir())
             if path.is_file() and path.name.upper().startswith(('LICENSE', 'LICENCE', 'COPYING', 'NOTICE', 'UNLICENSE'))]
    for path in found:
        texts.setdefault('\n'.join(line.rstrip() for line in path.read_text(errors='replace').strip().splitlines()), []).append(name)
    if not found:
        without.append(name + ('  ' + package['repository'] if package['repository'] else ''))
for text, names in texts.items():
    part('\n'.join(dict.fromkeys(names)), text)
part('Crates that name their licence but bring no text of it', '\n'.join(without))
