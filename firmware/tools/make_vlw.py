#!/usr/bin/env python3
"""Gera fontes suaves (formato .vlw do Processing) como arrays C para o TFT_eSPI.

Formato (big-endian), conforme TFT_eSPI/Extensions/Smooth_font.cpp:
  header 6 x int32: gCount, versao(11), tamanho, 0, ascent, descent
  por glifo 7 x int32: unicode, height, width, xAdvance, dY(topo acima da linha base), dX, 0
  bitmaps 8 bits (alpha) na mesma ordem dos glifos.
"""
import struct
import sys
from PIL import Image, ImageDraw, ImageFont

INTER = "/usr/share/fonts/opentype/inter/"

TEXT_CHARS = (
    "".join(chr(c) for c in range(32, 127))
    + "ÀÁÂÃÇÉÊÍÓÔÕÚÜàáâãçéêíóôõúü°·–−•…←→↑↓‹›"
)
DIGITS = " 0123456789:"
MID_CHARS = " 0123456789:/-+%"

FONTS = [
    # nome C,       arquivo,                      px,  caracteres
    ("fontTime",    INTER + "InterDisplay-Light.otf", 66, DIGITS),
    ("fontMid",     INTER + "InterDisplay-Light.otf", 36, MID_CHARS),
    ("fontText",    INTER + "Inter-Regular.otf",      19, TEXT_CHARS),
    ("fontSmall",   INTER + "Inter-Medium.otf",       14, TEXT_CHARS),
]


def build(path, px, chars):
    f = ImageFont.truetype(path, px)
    chars = sorted(set(chars), key=ord)
    glyphs = []
    for ch in chars:
        adv = int(round(f.getlength(ch)))
        x0, y0, x1, y1 = f.getbbox(ch, anchor="ls")
        w, h = max(0, x1 - x0), max(0, y1 - y0)
        if ch == " " or w == 0 or h == 0:
            glyphs.append((ord(ch), 0, 0, adv, 0, 0, b""))
            continue
        img = Image.new("L", (w, h), 0)
        ImageDraw.Draw(img).text((-x0, -y0), ch, font=f, fill=255, anchor="ls")
        glyphs.append((ord(ch), h, w, adv, -y0, x0, img.tobytes()))

    def top(c):
        return -f.getbbox(c, anchor="ls")[1]

    ascent = top("d") if "d" in chars else top("0")
    descent = f.getbbox("p", anchor="ls")[3] if "p" in chars else 0
    out = struct.pack(">6i", len(glyphs), 11, px, 0, ascent, descent)
    for u, h, w, adv, dy, dx, _ in glyphs:
        assert 0 <= w < 256 and 0 <= h < 256 and 0 <= adv < 256, (u, w, h, adv)
        out += struct.pack(">7i", u, h, w, adv, dy, dx, 0)
    for g in glyphs:
        out += g[6]
    return out


def to_c(name, data):
    lines = [f"// Gerado por tools/make_vlw.py - fonte Inter (SIL Open Font License)",
             f"const uint8_t {name}[] PROGMEM = {{"]
    for i in range(0, len(data), 24):
        lines.append("  " + ",".join(f"0x{b:02X}" for b in data[i:i + 24]) + ",")
    lines.append("};")
    return "\n".join(lines)


if __name__ == "__main__":
    out_path = sys.argv[1]
    parts = ["#pragma once", "#include <Arduino.h>", ""]
    total = 0
    for name, path, px, chars in FONTS:
        d = build(path, px, chars)
        total += len(d)
        parts.append(to_c(name, d))
        parts.append("")
        print(f"{name}: {len(d)} bytes")
    open(out_path, "w").write("\n".join(parts))
    print("total", total)
