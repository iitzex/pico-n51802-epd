#!/usr/bin/env python3
"""Generate QFN pinout SVGs for the nRF51802 (QFN48 and QFN32).

Pin lists come from the nRF51802 Product Specification v1.2:
- Table 1  (QFN48, section 2.2.1.1)
- Table 2  (QFN32, section 2.2.2.1)

QFN numbering: pin 1 at the top-left corner, counter-clockwise.

Usage: python3 scripts/gen-pinout.py
"""

import os

QFN48 = [
    "VDD", "DCC", "P0.30", "P0.00", "P0.01", "P0.02", "P0.03", "P0.04",
    "P0.05", "P0.06", "P0.07", "VDD", "VSS", "P0.08", "P0.09", "P0.10",
    "P0.11", "P0.12", "P0.13", "P0.14", "P0.15", "P0.16", "SWDIO/nRESET",
    "SWDCLK", "P0.17", "P0.18", "P0.19", "P0.20", "DEC2", "VDD_PA",
    "ANT1", "ANT2", "VSS", "VSS", "AVDD", "AVDD", "XC1", "XC2", "DEC1",
    "P0.21", "P0.22", "P0.23", "P0.24", "P0.25", "P0.26", "P0.27",
    "P0.28", "P0.29",
]

QFN32 = [
    "VDD", "DCC", "P0.00", "P0.02", "P0.03", "P0.04", "P0.06", "VDD",
    "VSS", "P0.08", "P0.09", "P0.12", "P0.14", "P0.16", "SWDIO/nRESET",
    "SWDCLK", "P0.17", "DEC2", "VDD_PA", "ANT1", "ANT2", "VSS", "VSS",
    "AVDD", "XC1", "XC2", "DEC1", "P0.21", "P0.26", "P0.27", "P0.28",
    "P0.29",
]

COLORS = {
    "swd": ("#ffa94d", "#000000", "SWD"),
    "power": ("#d0ebff", "#1c3d5a", "power"),
    "rf": ("#e5dbff", "#2b1a52", "RF"),
    "xc": ("#c3fae8", "#0b3d34", "clock"),
    "gpio": ("#f1f3f5", "#212529", "GPIO"),
}


def category(name):
    if "SWD" in name:
        return "swd"
    if name in ("ANT1", "ANT2"):
        return "rf"
    if name in ("XC1", "XC2"):
        return "xc"
    if name.startswith("P0."):
        return "gpio"
    return "power"


def side_positions(n, bx, by, size):
    """Return (x, y, rotation) centers and label anchors for each pin."""
    pitch = size / n
    out = []
    for i in range(n):                     # left, 1..n
        y = by + pitch * (i + 0.5)
        out.append((bx, y, "left"))
    for i in range(n):                     # bottom
        x = bx + pitch * (i + 0.5)
        out.append((x, by + size, "bottom"))
    for i in range(n):                     # right (bottom -> top)
        y = by + size - pitch * (i + 0.5)
        out.append((bx + size, y, "right"))
    for i in range(n):                     # top (right -> left)
        x = bx + size - pitch * (i + 0.5)
        out.append((x, by, "top"))
    return out


def build(pins, title, subtitle, filename):
    n_side = len(pins) // 4
    size = 320
    bx = by = 190
    canvas = 700
    stub = 18
    svg = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{canvas}" '
        f'height="{canvas}" viewBox="0 0 {canvas} {canvas}" '
        f'font-family="Helvetica, Arial, sans-serif">',
        '<rect width="100%" height="100%" fill="#ffffff"/>',
        f'<text x="{canvas/2}" y="40" text-anchor="middle" font-size="22" '
        f'font-weight="bold" fill="#212529">{title}</text>',
        f'<text x="{canvas/2}" y="64" text-anchor="middle" font-size="12" '
        f'fill="#495057">{subtitle}</text>',
        # package body
        f'<rect x="{bx}" y="{by}" width="{size}" height="{size}" rx="6" '
        f'fill="#f8f9fa" stroke="#343a40" stroke-width="2"/>',
        # pin 1 marker (outside the top-left corner)
        f'<circle cx="{bx-12}" cy="{by-12}" r="4" fill="#343a40"/>',
        f'<text x="{bx-20}" y="{by-9}" text-anchor="end" font-size="9" fill="#343a40">pin 1</text>',
    ]

    for idx, (x, y, side) in enumerate(side_positions(n_side, bx, by, size)):
        num = idx + 1
        name = pins[idx]
        fill, ink, _ = COLORS[category(name)]

        if side == "left":
            svg.append(f'<rect x="{x-stub}" y="{y-7}" width="{stub}" '
                       f'height="14" fill="{fill}" stroke="#868e96" stroke-width="0.7"/>')
            svg.append(f'<text x="{x-stub-6}" y="{y+3}" text-anchor="end" font-size="8" '
                       f'fill="#495057">{num}</text>')
            svg.append(f'<text x="{x+8}" y="{y+3}" font-size="9" fill="{ink}">{name}</text>')
        elif side == "right":
            svg.append(f'<rect x="{x}" y="{y-7}" width="{stub}" height="14" '
                       f'fill="{fill}" stroke="#868e96" stroke-width="0.7"/>')
            svg.append(f'<text x="{x+stub+6}" y="{y+3}" font-size="8" fill="#495057">{num}</text>')
            svg.append(f'<text x="{x-8}" y="{y+3}" text-anchor="end" font-size="9" '
                       f'fill="{ink}">{name}</text>')
        elif side == "bottom":
            svg.append(f'<rect x="{x-7}" y="{y}" width="14" height="{stub}" '
                       f'fill="{fill}" stroke="#868e96" stroke-width="0.7"/>')
            svg.append(f'<text x="{x}" y="{y+stub+11}" text-anchor="middle" '
                       f'font-size="8" fill="#495057">{num}</text>')
            svg.append(f'<text x="{x}" y="{y-8}" text-anchor="middle" font-size="9" '
                       f'fill="{ink}">{name}</text>')
        else:  # top
            svg.append(f'<rect x="{x-7}" y="{y-stub}" width="14" height="{stub}" '
                       f'fill="{fill}" stroke="#868e96" stroke-width="0.7"/>')
            svg.append(f'<text x="{x}" y="{y-stub-4}" text-anchor="middle" '
                       f'font-size="8" fill="#495057">{num}</text>')
            svg.append(f'<text x="{x}" y="{y+10}" text-anchor="middle" font-size="9" '
                       f'fill="{ink}">{name}</text>')

    # center label
    svg.append(f'<text x="{bx+size/2}" y="{by+size/2-6}" text-anchor="middle" '
               f'font-size="15" font-weight="bold" fill="#212529">nRF51802</text>')
    svg.append(f'<text x="{bx+size/2}" y="{by+size/2+12}" text-anchor="middle" '
               f'font-size="10" fill="#495057">top view</text>')

    # legend
    lx, ly = 40, 620
    svg.append(f'<text x="{lx}" y="{ly-14}" font-size="11" font-weight="bold" '
               f'fill="#212529">Legend</text>')
    items = [("swd", "SWD (debug)"), ("power", "Power / decoupling"),
             ("rf", "RF"), ("xc", "Clock"), ("gpio", "GPIO")]
    for i, (key, label) in enumerate(items):
        fill, _, _ = COLORS[key]
        y = ly + i * 16
        svg.append(f'<rect x="{lx}" y="{y-9}" width="14" height="10" fill="{fill}" '
                   f'stroke="#868e96" stroke-width="0.7"/>')
        svg.append(f'<text x="{lx+20}" y="{y}" font-size="10" fill="#495057">{label}</text>')

    # note
    svg.append(f'<text x="{canvas-30}" y="620" text-anchor="end" font-size="10" '
               f'fill="#495057">Pin 1 = top-left, numbering counter-clockwise</text>')
    svg.append(f'<text x="{canvas-30}" y="636" text-anchor="end" font-size="10" '
               f'fill="#495057">Exposed centre pad → GND</text>')
    svg.append(f'<text x="{canvas-30}" y="660" text-anchor="end" font-size="9" '
               f'fill="#868e96">Source: nRF51802 Product Specification v1.2</text>')

    svg.append('</svg>')
    docs = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs")
    path = os.path.normpath(os.path.join(docs, filename))
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(svg) + "\n")
    print(f"wrote {path}")


build(QFN48, "nRF51802 – QFN48 (QFAA)",
      "6 x 6 mm, 48 pins, 31 GPIOs", "nrf51802-qfn48-pinout.svg")
build(QFN32, "nRF51802 – QFN32 (QCAA)",
      "5 x 5 mm, 32 pins, 16 GPIOs", "nrf51802-qfn32-pinout.svg")
