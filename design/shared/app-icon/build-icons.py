#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["pillow==12.0.0", "zopfli==0.4.0"]
# ///
"""Makes every app icon from the drawings in source/.

Run: uv run build-icons.py
Needs rsvg-convert. The same drawings always give the same files.
"""

import io
import json
import re
import shutil
import struct
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

import zopfli.png
from PIL import Image

HERE = Path(__file__).resolve().parent
SOURCE = HERE / "source"
SVG = "{http://www.w3.org/2000/svg}"

# An Android adaptive icon is 108 dp wide, of which a mask shows the middle 72.
# On the 1024 canvas of the drawings that is this window.
VISIBLE = "170.667 170.667 682.667 682.667"


# Drawings

def source(name):
    return (SOURCE / f"{name}.svg").read_text()


def nested(name, attributes):
    """A source drawing, to be placed inside another one."""
    return re.sub(r"<svg [^>]*?viewBox=\"([^\"]*)\"", f"<svg {attributes}",
                  source(name), count=1)


def drawing(body, size=1024):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {size} {size}">'
            f"{body}</svg>")


def visible(name):
    """The part of an adaptive layer that a mask shows, over the whole canvas."""
    return nested(name, f'width="1024" height="1024" viewBox="{VISIBLE}"')


# Without rounded corners: the system or the browser cuts the shape.
FULL_BLEED = drawing(visible("background") + visible("foreground"))

ROUND = drawing('<defs><clipPath id="round"><circle cx="512" cy="512" r="470"/></clipPath></defs>'
                f'<g clip-path="url(#round)">{visible("background")}{visible("foreground")}</g>')

IOS_DARK = drawing(visible("foreground"))
IOS_TINTED = drawing('<path d="M0 0H1024V1024H0Z"/>' + visible("foreground"))


def macos():
    """The tile of icon.svg at Apple's 824 px, with the shadow of Apple's template."""
    tile = re.search(r'<path fill="url\(#tile\)" d="([^"]+)"', source("icon")).group(1)
    scale = 824 / 896
    place = f"translate(512 512) scale({scale:.6f}) translate(-512 -512)"
    return drawing(
        '<defs><filter id="drop" x="-10%" y="-10%" width="120%" height="125%">'
        '<feGaussianBlur stdDeviation="14"/></filter></defs>'
        f'<g transform="translate(0 12)" filter="url(#drop)" opacity="0.4"><path transform="{place}" d="{tile}"/></g>'
        f'<g transform="{place}">' + nested("icon", 'width="1024" height="1024" viewBox="0 0 1024 1024"') + "</g>")


def icon(size):
    """Small sizes have their own, simpler drawing."""
    return source("icon-small" if size <= 32 else "icon")


def macos_icon(size):
    return source("icon-small-macos") if size <= 32 else macos()


# Pixels

packed = {}  # Several platforms want the same picture; compressing is the slow part.

def render(svg, size):
    png = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size)],
                         input=svg.encode(), stdout=subprocess.PIPE, check=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGBA")


def png_bytes(image):
    """A small PNG with the same pixels, and nothing but the pixels."""
    key = image.mode, image.size, image.tobytes()
    if key not in packed:
        out = io.BytesIO()
        image.save(out, "PNG", optimize=True)
        packed[key] = out.getvalue()
        # Above 512 px zopfli takes minutes to save a few kilobytes. It may also
        # turn grey RGB into a grey file, which Xcode and Windows may not expect.
        if image.width <= 512 and image.mode in ("L", "LA"):
            packed[key] = min(packed[key], zopfli.png.optimize(
                packed[key], num_iterations=5, num_iterations_large=1), key=len)
    return packed[key]


def grey(image):
    """The icon has no colour, so one channel says it all."""
    opaque = image.getchannel("A").getextrema()[0] == 255
    return image.convert("L" if opaque else "LA")


def write(path, content):
    path = HERE / path
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(content, str):
        content = content.encode()
    path.write_bytes(content)


def write_png(path, image):
    write(path, png_bytes(image))


# Windows

def ico_bitmap(image):
    """An uncompressed entry: every version of Windows reads these at small sizes."""
    width, height = image.size
    header = struct.pack("<IiiHHIIiiII", 40, width, height * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    colours = image.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
    row = (width + 31) // 32 * 4
    mask = bytearray(row * height)
    alpha = image.getchannel("A").load()
    for y in range(height):
        for x in range(width):
            if alpha[x, y] == 0:
                mask[(height - 1 - y) * row + x // 8] |= 0x80 >> x % 8
    return header + colours + bytes(mask)


def windows_icon(size):
    """Icons on Windows have no margin, so the tile fills the picture."""
    if size <= 32:
        return source("icon-small")
    return source("icon").replace('viewBox="0 0 1024 1024"', 'viewBox="64 64 896 896"')


def ico(sizes):
    entries, data = b"", b""
    start = 6 + 16 * len(sizes)
    for size in sizes:
        image = render(windows_icon(size), size)
        body = png_bytes(image) if size >= 256 else ico_bitmap(image)
        entries += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32,
                               len(body), start + len(data))
        data += body
    return struct.pack("<HHH", 0, 1, len(sizes)) + entries + data


# macOS

def icns_channel(values):
    """Apple's run-length code: 0-127 copies n+1 bytes, 128-255 repeats one n-125 times."""
    out, i, literal = bytearray(), 0, bytearray()

    def flush():
        while literal:
            part = literal[:128]
            out.append(len(part) - 1)
            out.extend(part)
            del literal[:128]

    while i < len(values):
        run = 1
        while i + run < len(values) and run < 130 and values[i + run] == values[i]:
            run += 1
        if run >= 3:
            flush()
            out.extend((run + 125, values[i]))
        else:
            literal.extend(values[i:i + run])
        i += run
    flush()
    return bytes(out)


def icns_argb(image):
    return b"ARGB" + b"".join(icns_channel(image.getchannel(c).tobytes()) for c in "ARGB")


def icns():
    # Type, pixels. The two 1x small sizes are ARGB because older systems
    # show PNG data in them wrongly.
    types = [("ic04", 16), ("ic11", 32), ("ic05", 32), ("ic12", 64), ("ic07", 128),
             ("ic13", 256), ("ic08", 256), ("ic14", 512), ("ic09", 512), ("ic10", 1024)]
    body = b""
    for kind, size in types:
        image = render(macos_icon(size), size)
        data = icns_argb(image) if kind in ("ic04", "ic05") else png_bytes(image)
        body += kind.encode() + struct.pack(">I", len(data) + 8) + data
    return b"icns" + struct.pack(">I", len(body) + 8) + body


# Android

ANDROID = "http://schemas.android.com/apk/res/android"
AAPT = "http://schemas.android.com/aapt"


def android_colour(colour, opacity="1"):
    return f"#{round(float(opacity) * 255):02X}{colour.lstrip('#').upper()}"


def android_gradient(element, name):
    kind = element.tag.removeprefix(SVG)
    if kind == "linearGradient":
        shape = 'android:type="linear" ' + " ".join(
            f'android:{to}="{element.get(at)}"'
            for to, at in (("startX", "x1"), ("startY", "y1"), ("endX", "x2"), ("endY", "y2")))
    else:
        shape = 'android:type="radial" ' + " ".join(
            f'android:{to}="{element.get(at)}"'
            for to, at in (("centerX", "cx"), ("centerY", "cy"), ("gradientRadius", "r")))
    stops = "".join(
        f'\n                <item android:offset="{s.get("offset")}" '
        f'android:color="{android_colour(s.get("stop-color"), s.get("stop-opacity", "1"))}"/>'
        for s in element)
    return (f'\n        <aapt:attr name="android:{name}">\n            <gradient {shape}>{stops}'
            "\n            </gradient>\n        </aapt:attr>")


def vector_drawable(name, dp):
    """Turns a drawing made of plain paths and gradients into an Android vector."""
    root = ET.fromstring(source(name))
    size = root.get("viewBox").split()[2]
    gradients = {g.get("id"): g for g in root.iterfind(f"{SVG}defs/*")}
    paths = ""
    for path in root.iterfind(f"{SVG}path"):
        attributes, children = [("pathData", path.get("d"))], ""
        for paint, colour, alpha in (("fill", "fillColor", "fillAlpha"),
                                     ("stroke", "strokeColor", "strokeAlpha")):
            value = path.get(paint, "none")
            if value == "none":
                continue
            if value.startswith("url("):
                children += android_gradient(gradients[value[5:-1]], colour)
            else:
                attributes.append((colour, android_colour(value)))
            if path.get(f"{paint}-opacity"):
                attributes.append((alpha, path.get(f"{paint}-opacity")))
        if path.get("stroke-width"):
            attributes.append(("strokeWidth", path.get("stroke-width")))
        if path.get("fill-rule") == "evenodd":
            attributes.append(("fillType", "evenOdd"))
        text = "".join(f'\n        android:{k}="{v}"' for k, v in attributes)
        paths += f"\n    <path{text}" + (f">{children}\n    </path>" if children else "/>")
    aapt = f'\n    xmlns:aapt="{AAPT}"' if "aapt:" in paths else ""
    return (f'<?xml version="1.0" encoding="utf-8"?>\n<vector xmlns:android="{ANDROID}"{aapt}\n'
            f'    android:width="{dp}dp"\n    android:height="{dp}dp"\n'
            f'    android:viewportWidth="{size}"\n    android:viewportHeight="{size}">{paths}\n</vector>\n')


def android():
    res = Path("android/res")
    layers = ("background", "foreground", "monochrome")
    adaptive = (f'<?xml version="1.0" encoding="utf-8"?>\n<adaptive-icon xmlns:android="{ANDROID}">\n'
                + "".join(f'    <{n} android:drawable="@drawable/ic_launcher_{n}"/>\n' for n in layers)
                + "</adaptive-icon>\n")
    for name in ("ic_launcher", "ic_launcher_round"):
        write(res / f"mipmap-anydpi-v26/{name}.xml", adaptive)
    for name in layers:
        write(res / f"drawable/ic_launcher_{name}.xml", vector_drawable(name, 108))
    write(res / "drawable/ic_notification.xml", vector_drawable("notification", 24))
    for density, size in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
        write_png(res / f"mipmap-{density}/ic_launcher.png", grey(render(source("icon"), size)))
        write_png(res / f"mipmap-{density}/ic_launcher_round.png", grey(render(ROUND, size)))


# iOS

def ios():
    folder = Path("ios/AppIcon.appiconset")
    # Apple refuses an app whose main icon has an alpha channel.
    write_png(folder / "AppIcon.png", render(FULL_BLEED, 1024).convert("RGB"))
    write_png(folder / "AppIcon-dark.png", render(IOS_DARK, 1024))
    write_png(folder / "AppIcon-tinted.png", render(IOS_TINTED, 1024).convert("RGB"))
    images = []
    for name, look in (("AppIcon", None), ("AppIcon-dark", "dark"), ("AppIcon-tinted", "tinted")):
        image = {"filename": f"{name}.png", "idiom": "universal", "platform": "ios", "size": "1024x1024"}
        if look:
            image["appearances"] = [{"appearance": "luminosity", "value": look}]
        images.append(image)
    write(folder / "Contents.json",
          json.dumps({"images": images, "info": {"author": "xcode", "version": 1}}, indent=2) + "\n")


# Linux and web

def compact(svg):
    svg = re.sub(r"<!--.*?-->", "", svg, flags=re.S)
    return re.sub(r">\s+<", "><", svg).strip() + "\n"


def linux():
    theme = Path("linux/hicolor")
    for size in (16, 24, 32, 48, 64, 128, 256, 512):
        write_png(theme / f"{size}x{size}/apps/sotto.png", grey(render(icon(size), size)))
    write(theme / "scalable/apps/sotto.svg", compact(source("icon")))
    write(theme / "symbolic/apps/sotto-symbolic.svg", compact(source("symbolic")))


def web():
    write("web/favicon.svg", compact(source("icon-small")))
    write("web/favicon.ico", ico([16, 32, 48]))
    write_png("web/apple-touch-icon.png", grey(render(FULL_BLEED, 180)))
    for size in (192, 512):
        write_png(f"web/icon-{size}.png", grey(render(source("icon"), size)))
        write_png(f"web/maskable-{size}.png", grey(render(FULL_BLEED, size)))
    monochrome = source("monochrome").replace('viewBox="0 0 1024 1024"', f'viewBox="{VISIBLE}"')
    write("web/monochrome.svg", compact(monochrome))
    write_png("web/monochrome-512.png", grey(render(monochrome, 512)))


def main():
    for folder in ("linux", "windows", "macos", "android", "ios", "web"):
        shutil.rmtree(HERE / folder, ignore_errors=True)
    linux()
    write("windows/sotto.ico", ico([16, 20, 24, 32, 40, 48, 64, 256]))
    write("macos/Sotto.icns", icns())
    write_png("macos/sotto-1024.png", render(macos(), 1024))
    android()
    ios()
    web()


if __name__ == "__main__":
    main()
