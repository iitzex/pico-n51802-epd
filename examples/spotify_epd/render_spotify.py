#!/usr/bin/env python3
"""Render macOS Spotify "now playing" into a 400x300 three-colour EPD image.

This is the host-side renderer for the WFT0420CZ15 tag (nRF51802, UC8176,
400x300 black/white/red). The tag itself has no network and only owns 8 KB of
app RAM, so the Mac does everything that needs memory or the internet:

    osascript (Spotify) -> artwork download -> compose 400x300 RGB
    -> `tools/epd_send.py` quantizes and streams the two planes over BLE

Layout (human view, 400x300 landscape; the panel is mounted 180 degrees
rotated relative to its RAM addressing, which `tools/epd_send.py` handles):

    +-------------------------------+
    |                           +---+   cover: 160x160 square, top-right
    |                           |   |
    |                           |   |
    |                           +---+
    |                    title line |   title: white on red, right aligned
    |                   artist line |   artist: black, right aligned
    |                               |
    +-------------------------------+

Only the host side is needed here: unlike the CC2640 reference project this
board already runs a generic BLE image receiver (`firmware/apps/epd_ble.c`),
so there is no Spotify-specific firmware.

Requires: pillow (see requirements.txt).
"""

from __future__ import annotations

import argparse
import io
import json
import subprocess
import sys
import urllib.request
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path

from PIL import Image, ImageDraw, ImageEnhance, ImageFont, ImageOps

# --- layout -----------------------------------------------------------------

WIDTH = 400
HEIGHT = 300

COVER_SIZE = 160
COVER_X = WIDTH - COVER_SIZE          # 240: flush to the right edge
COVER_Y = 0                           # flush to the top edge

TEXT_TOP = COVER_SIZE                 # text starts below the cover
TEXT_GAP = 14                         # breathing room under the cover
TEXT_H = HEIGHT - TEXT_TOP            # 140 px tall text column on the right
MARGIN = 10                           # left/right padding for the text block

RED = (220, 40, 40)
BLACK = (0, 0, 0)
WHITE = (255, 255, 255)
COVER_PLACEHOLDER = (236, 236, 236)

# --- fonts (macOS CJK, bold sans for e-paper clarity) -----------------------

FONT_BOLD = [
    ("/System/Library/Fonts/Hiragino Sans GB.ttc", 2),   # W6
    ("/System/Library/Fonts/STHeiti Medium.ttc", 0),
    ("/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0),
    ("/System/Library/Fonts/Helvetica.ttc", 0),
]
FONT_REGULAR = [
    ("/System/Library/Fonts/Hiragino Sans GB.ttc", 0),   # W3
    ("/System/Library/Fonts/STHeiti Light.ttc", 0),
    ("/System/Library/Fonts/STHeiti Medium.ttc", 0),
    ("/System/Library/Fonts/Supplemental/Arial Unicode.ttf", 0),
    ("/System/Library/Fonts/Helvetica.ttc", 0),
]


@lru_cache(maxsize=None)
def _load_font(size: int, bold: bool) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    """Largest e-paper-friendly font available, cached per (size, bold)."""
    for path, index in (FONT_BOLD if bold else FONT_REGULAR):
        try:
            return ImageFont.truetype(path, size=size, index=index)
        except Exception:
            continue
    return ImageFont.load_default()


@dataclass
class Track:
    state: str          # playing / paused / stopped
    name: str
    artist: str
    album: str = ""
    artwork_url: str = ""


# --- Spotify (macOS desktop app, no Web API key) ----------------------------


def _run_osascript(script: str, timeout: float = 5.0) -> str:
    result = subprocess.run(["osascript", "-e", script],
                            capture_output=True, text=True, timeout=timeout)
    if result.returncode != 0:
        message = (result.stderr or result.stdout).strip()
        raise RuntimeError(message or "osascript failed")
    return result.stdout.strip()


def get_spotify_track() -> Track:
    """Read the current track from the macOS Spotify app via AppleScript."""
    sep = "|||"
    script = (
        'tell application "Spotify" to '
        '{player state as string, "|||", name of current track, "|||", '
        'artist of current track, "|||", album of current track, "|||", '
        'artwork url of current track}'
    )
    out = _run_osascript(script)
    parts = [p.strip().strip(",").strip() for p in out.split(sep)]
    if len(parts) != 5:
        raise RuntimeError(f"unexpected Spotify output: {out!r}")
    state, name, artist, album, artwork_url = parts
    return Track(state=state.lower(), name=name, artist=artist,
                 album=album, artwork_url=artwork_url)


def fetch_artwork(url: str, timeout: float = 10.0) -> Image.Image | None:
    if not url:
        return None
    try:
        request = urllib.request.Request(url, headers={"User-Agent": "n51802-epd/1.0"})
        with urllib.request.urlopen(request, timeout=timeout) as response:
            data = response.read()
        return Image.open(io.BytesIO(data)).convert("RGB")
    except Exception as exc:                       # noqa: BLE001 - best effort
        print(f"[warn] artwork download failed: {exc}", file=sys.stderr)
        return None


# --- text fitting -----------------------------------------------------------


def _line_height(font: ImageFont.ImageFont) -> int:
    ascent, descent = font.getmetrics()
    return ascent + descent


def _wrap(draw: ImageDraw.ImageDraw, text: str, font: ImageFont.ImageFont,
          max_width: float, max_lines: int) -> tuple[list[str], bool]:
    """Greedy wrap that never exceeds max_width, breaking per glyph if needed."""
    text = " ".join((text or "").split())
    if not text:
        return ["-"], False

    def width(s: str) -> float:
        return draw.textlength(s, font=font)

    def fit_count(s: str) -> int:
        lo, hi = 0, len(s)
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if width(s[:mid]) <= max_width:
                lo = mid
            else:
                hi = mid - 1
        return lo

    lines: list[str] = []
    rest = text
    while rest and len(lines) < max_lines:
        n = fit_count(rest)
        if n >= len(rest):
            lines.append(rest)
            rest = ""
            break
        if n == 0:
            n = 1
        cut = rest.rfind(" ", 0, n + 1)
        if cut <= 0:
            cut = n
        lines.append(rest[:cut].rstrip())
        rest = rest[cut:].lstrip()

    truncated = bool(rest)
    if truncated and lines:
        last = lines[-1]
        while last and width(last + "…") > max_width:
            last = last[:-1]
        lines[-1] = (last + "…") if last else "…"
    return (lines or ["-"]), truncated


def _fit_block(draw: ImageDraw.ImageDraw, text: str, max_width: float,
               max_height: float, max_size: int, min_size: int,
               max_lines: int, bold: bool) -> dict:
    """Pick the largest size whose wrapped lines fit the box without clipping."""
    best = None
    for size in range(max_size, min_size - 1, -1):
        font = _load_font(size, bold)
        lines, truncated = _wrap(draw, text, font, max_width, max_lines)
        line_h = _line_height(font)
        total_h = line_h * len(lines)
        fits_w = all(draw.textlength(line, font=font) <= max_width + 0.5
                     for line in lines)
        fits_h = total_h <= max_height
        candidate = {
            "font": font, "lines": lines, "line_h": line_h,
            "total_h": total_h, "truncated": truncated,
            "score": (fits_h and fits_w and not truncated, not truncated,
                      fits_h, size),
        }
        if best is None or candidate["score"] > best["score"]:
            best = candidate
        if fits_h and fits_w and not truncated:
            break
    return best


# --- composition ------------------------------------------------------------


def _preprocess_cover(img: Image.Image) -> Image.Image:
    """Tame saturation/contrast so warm photos dither cleanly to black/white/red."""
    img = ImageEnhance.Color(img).enhance(0.80)
    img = ImageEnhance.Contrast(img).enhance(1.15)
    img = ImageEnhance.Brightness(img).enhance(1.02)
    return ImageEnhance.Sharpness(img).enhance(1.25)


def _paste_cover(img: Image.Image, draw: ImageDraw.ImageDraw,
                 art: Image.Image | None) -> None:
    if art is not None:
        cover = ImageOps.fit(art.convert("RGB"), (COVER_SIZE, COVER_SIZE),
                             method=Image.LANCZOS, centering=(0.5, 0.5))
        img.paste(_preprocess_cover(cover), (COVER_X, COVER_Y))
        return

    draw.rectangle([COVER_X, COVER_Y, COVER_X + COVER_SIZE - 1,
                    COVER_Y + COVER_SIZE - 1], fill=COVER_PLACEHOLDER, outline=BLACK)
    font = _load_font(20, True)
    message = "No Art"
    bbox = draw.textbbox((0, 0), message, font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    draw.text((COVER_X + (COVER_SIZE - tw) // 2 - bbox[0],
               COVER_Y + (COVER_SIZE - th) // 2 - bbox[1]),
              message, font=font, fill=BLACK)


def _draw_text_block(img: Image.Image, draw: ImageDraw.ImageDraw, track: Track) -> None:
    right_x = WIDTH - MARGIN
    max_width = WIDTH - 2 * MARGIN

    # Title first, artist below, both right aligned under the cover.
    title = _fit_block(draw, track.name, max_width, 72, 36, 16, 2, bold=True)
    artist = _fit_block(draw, track.artist, max_width, 42, 26, 12, 2, bold=False)

    title_h = title["line_h"] * len(title["lines"])
    artist_h = artist["line_h"] * len(artist["lines"])
    gap = 6
    y = TEXT_TOP + TEXT_GAP

    for line in title["lines"]:
        bbox = draw.textbbox((right_x, y), line, font=title["font"], anchor="ra")
        draw.rectangle([bbox[0] - 4, bbox[1] - 1, bbox[2] + 4, bbox[3] + 1], fill=RED)
        draw.text((right_x, y), line, font=title["font"], fill=WHITE, anchor="ra")
        y += title["line_h"]

    y += gap
    for line in artist["lines"]:
        draw.text((right_x, y), line, font=artist["font"], fill=BLACK, anchor="ra")
        y += artist["line_h"]


def render_now_playing(track: Track, art: Image.Image | None) -> Image.Image:
    """Compose the 400x300 human-view image (no rotation, no dithering)."""
    img = Image.new("RGB", (WIDTH, HEIGHT), WHITE)
    draw = ImageDraw.Draw(img)
    _paste_cover(img, draw, art)
    _draw_text_block(img, draw, track)
    return img


def render_for(track: Track, *, download: bool = True) -> Image.Image:
    art = fetch_artwork(track.artwork_url) if download else None
    return render_now_playing(track, art)


def idle_track() -> Track:
    return Track(state="stopped", name="Spotify 未播放",
                 artist="在 Mac 上按播放", album="", artwork_url="")


# --- standalone preview -----------------------------------------------------


def main() -> int:
    ap = argparse.ArgumentParser(description="Render Spotify now-playing to a 400x300 preview.")
    ap.add_argument("--out", default=str(Path(__file__).with_name("spotify_preview.png")))
    ap.add_argument("--name")
    ap.add_argument("--artist")
    ap.add_argument("--album")
    ap.add_argument("--artwork-url")
    ap.add_argument("--state")
    ap.add_argument("--idle", action="store_true", help="render the idle screen")
    ap.add_argument("--json", action="store_true", help="print the track as JSON")
    args = ap.parse_args()

    if args.idle:
        track = idle_track()
    else:
        try:
            track = get_spotify_track()
        except Exception as exc:                   # noqa: BLE001
            print(f"[warn] cannot read Spotify: {exc}", file=sys.stderr)
            track = idle_track()

    if args.state:
        track.state = args.state
    if args.name:
        track.name = args.name
    if args.artist:
        track.artist = args.artist
    if args.album:
        track.album = args.album
    if args.artwork_url:
        track.artwork_url = args.artwork_url

    if args.json:
        print(json.dumps(track.__dict__, ensure_ascii=False))

    img = render_for(track)
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)
    print(f"[ok] wrote {out} ({WIDTH}x{HEIGHT})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
