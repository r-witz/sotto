#!/usr/bin/env python3
"""Builds the fonts of the three Sotto apps from the official variable Inter.

    uv run --with fonttools==4.69.1 --with brotli==1.2.1 build-fonts.py

Input:   mobile/InterVariable.ttf  Inter 4.1 as released, unchanged; the phone app uses it directly
         cuts.json                 the text styles of the desktop app
Output:  desktop/*.ttf             one static font per text style, with its spacing built in
         web/*.woff2, fonts.css    the variable font, split by script

GPUI can neither move the axes of a variable font nor change the letter spacing.
So each desktop text style gets a font family of its own, with exactly one face.
The same input always gives the same bytes.
"""

import hashlib
import json
import unicodedata
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from fontTools import subset
from fontTools.ttLib import TTFont, newTable
from fontTools.ttLib.tables.ttProgram import Program
from fontTools.varLib import instancer

HERE = Path(__file__).resolve().parent
INTER = HERE / "mobile" / "InterVariable.ttf"
OUTPUTS = ("desktop", "web")
INTER_SHA256 = "4989b125924991b90d05b2d16e0e388c48f7d5bb8b30539bbf9c755278d0ccaf"

MARK = 3  # the class of combining marks in the font's GDEF table

# The ranges of Google Fonts, so a page loads only the scripts it shows.
# Whatever Inter has beyond them goes into the last file, "symbols".
SCRIPTS = {
    "latin": "0000-00FF 0131 0152-0153 02BB-02BC 02C6 02DA 02DC 0304 0308 0329 2000-206F 20AC 2122 2191 2193 2212 2215 FEFF FFFD",
    "latin-ext": "0100-02BA 02BD-02C5 02C7-02CC 02CE-02D7 02DD-02FF 0304 0308 0329 1D00-1DBF 1E00-1E9F 1EF2-1EFF 2020 20A0-20AB 20AD-20C4 2113 2C60-2C7F A720-A7FF",
    "vietnamese": "0102-0103 0110-0111 0128-0129 0168-0169 01A0-01A1 01AF-01B0 0300-0301 0303-0304 0308-0309 0323 0329 1EA0-1EF9 20AB",
    "greek": "0370-0377 037A-037F 0384-038A 038C 038E-03A1 03A3-03FF",
    "greek-ext": "1F00-1FFF",
    "cyrillic": "0301 0400-045F 0490-0491 04B0-04B1 2116",
    "cyrillic-ext": "0460-052F 1C80-1C8A 20B4 2DE0-2DFF A640-A69F FE2E-FE2F",
}


def open_inter():
    data = INTER.read_bytes()
    if hashlib.sha256(data).hexdigest() != INTER_SHA256:
        raise SystemExit(f"{INTER.name} is not the file of the Inter 4.1 release")
    # Keeping the timestamp of the release makes the output reproducible.
    font = TTFont(INTER, recalcTimestamp=False)
    # The release says nothing about hinting, so FreeType hints it by itself, and Chrome on Linux then draws small text
    # up to 5% wider. These two tables, the same as in the fonts of Google, ask for smooth drawing without hinting.
    font["gasp"] = newTable("gasp")
    font["gasp"].version = 1
    font["gasp"].gaspRange = {0xFFFF: 15}
    font["prep"] = newTable("prep")
    font["prep"].program = Program()
    font["prep"].program.fromAssembly(["PUSHW[]", "511", "SCANCTRL[]", "PUSHB[]", "4", "SCANTYPE[]"])
    return font


def add_spacing(font, letter_em, word_em):
    """Does what CSS does: adds the spacing after each character, never after a combining mark."""
    units = font["head"].unitsPerEm
    marks = combining_marks(font)
    spaces = word_spaces(font)
    metrics = font["hmtx"].metrics
    for glyph, (advance, bearing) in metrics.items():
        if advance == 0 or glyph in marks:
            continue
        extra = letter_em + (word_em if glyph in spaces else 0)
        metrics[glyph] = (max(0, advance + round(extra * units)), bearing)


def switch_off_contextual_forms(font):
    """Chromium draws "->" and "3:42" without Inter's contextual forms when text has letter spacing."""
    for record in font["GSUB"].table.FeatureList.FeatureRecord:
        if record.FeatureTag == "calt":
            record.Feature.LookupListIndex = []
            record.Feature.LookupCount = 0


def combining_marks(font):
    """The marks of the font's own table and those that only Unicode knows as marks."""
    classes = font["GDEF"].table.GlyphClassDef.classDefs
    marks = {glyph for glyph, glyph_class in classes.items() if glyph_class == MARK}
    return marks | {glyph for point, glyph in font.getBestCmap().items() if unicodedata.category(chr(point))[0] == "M"}


def word_spaces(font):
    """The space, the no-break space and what features such as tabular digits put in their place."""
    cmap = font.getBestCmap()
    spaces = {cmap[0x20], cmap[0xA0]}
    for lookup in font["GSUB"].table.LookupList.Lookup:
        for table in lookup.SubTable:
            table = getattr(table, "ExtSubTable", table)
            if table.LookupType == 1:
                spaces |= {new for old, new in table.mapping.items() if old in spaces}
    return spaces


def rename(font, cut):
    """Gives the modified font its own name. Copyright, designer and licence stay as they are."""
    name = font["name"]
    postscript_name = cut["name"].replace(" ", "")
    for record in (16, 17, 21, 22, 25):
        name.removeNames(nameID=record)
    changed = {
        1: cut["name"],
        2: "Regular",
        3: f"4.1;Sotto;{postscript_name}",
        4: cut["name"],
        6: postscript_name,
        10: f"Inter 4.1, modified for Sotto: weight {cut['wght']}, optical size {cut['opsz']}, "
        f"letter spacing {cut['letterSpacingEm']} em, word spacing {cut['wordSpacingEm']} em.",
    }
    for record, text in changed.items():
        name.removeNames(nameID=record)
        name.setName(text, record, 3, 1, 0x409)


def build_cut(cut, folder):
    font = open_inter()
    axes = {axis.axisTag: axis for axis in font["fvar"].axes}
    # Browsers use the font size as optical size and stop at the ends of the axis.
    optical_size = min(max(cut["opsz"], axes["opsz"].minValue), axes["opsz"].maxValue)
    instancer.instantiateVariableFont(font, {"wght": cut["wght"], "opsz": optical_size}, inplace=True)
    if "STAT" in font:
        del font["STAT"]
    font["OS/2"].usWeightClass = cut["wght"]
    # Says that the family name is complete, so Windows does not read a word such as "Wide" in it as a width.
    font["OS/2"].fsSelection |= 1 << 8
    add_spacing(font, cut["letterSpacingEm"], cut["wordSpacingEm"])
    if cut["letterSpacingEm"]:
        switch_off_contextual_forms(font)
    rename(font, cut)
    path = folder / "desktop" / f"{cut['name'].replace(' ', '')}.ttf"
    font.save(path)
    return path


def parse_ranges(text):
    points = set()
    for part in text.split():
        first, _, last = part.partition("-")
        points |= set(range(int(first, 16), int(last or first, 16) + 1))
    return points


def format_ranges(points):
    ranges = []
    for point in sorted(points):
        if ranges and point == ranges[-1][1] + 1:
            ranges[-1][1] = point
        else:
            ranges.append([point, point])
    return ", ".join(f"U+{a:04X}" if a == b else f"U+{a:04X}-{b:04X}" for a, b in ranges)


def web_parts():
    inter = set(open_inter().getBestCmap())
    parts = {script: parse_ranges(text) for script, text in SCRIPTS.items()}
    # A browser asks the last matching rule first: rare scripts come first in the file.
    symbols = inter - set().union(*parts.values())
    return {"symbols": symbols, **dict(reversed(parts.items()))}


def build_web_part(script, points, folder):
    font = open_inter()
    subsetter = subset.Subsetter(subset.Options(layout_features=["*"], notdef_outline=True))
    subsetter.populate(unicodes=points)
    subsetter.subset(font)
    instancer.instantiateVariableFont(font, {"wght": (400, 800)}, inplace=True)
    font.flavor = "woff2"
    path = folder / "web" / f"inter-{script}.woff2"
    font.save(path)
    return path


def font_face(script, points):
    return f"""@font-face {{
  font-family: 'Inter';
  font-style: normal;
  font-weight: 400 800;
  font-display: swap;
  src: url(inter-{script}.woff2) format('woff2');
  unicode-range: {format_ranges(points)};
}}
"""


def publish(built, output):
    """Replaces the files one by one, so whoever reads the folder meanwhile never finds a font missing."""
    output.mkdir(exist_ok=True)
    for path in built.iterdir():
        path.replace(output / path.name)
        yield output / path.name


def main():
    cuts = json.loads((HERE / "cuts.json").read_text())["cuts"]
    parts = web_parts()
    with TemporaryDirectory(dir=HERE, prefix=".build-") as temporary, ProcessPoolExecutor(max_tasks_per_child=1) as pool:
        # A fresh process for each file: fontTools packs tables differently after earlier work in the same one.
        folder = Path(temporary)
        for name in OUTPUTS:
            (folder / name).mkdir()
        jobs = [pool.submit(build_cut, cut, folder) for cut in cuts]
        jobs += [pool.submit(build_web_part, *part, folder) for part in parts.items()]
        for job in jobs:
            path = job.result()
            print(f"{path.stat().st_size:>9,}  {path.relative_to(folder)}")
        (folder / "web" / "fonts.css").write_text("".join(font_face(*part) for part in parts.items()))
        for name in OUTPUTS:
            current = set(publish(folder / name, HERE / name))
            for old in set((HERE / name).iterdir()) - current:
                old.unlink()


if __name__ == "__main__":
    main()
