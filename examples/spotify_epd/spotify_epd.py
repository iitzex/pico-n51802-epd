#!/usr/bin/env python3
"""Show macOS Spotify "now playing" on the WFT0420CZ15 tag over BLE.

The Mac reads Spotify (osascript), downloads the album art, composes a
400x300 three-colour image and streams it to the tag running the generic
`epd_ble` firmware. There is no Spotify-specific firmware on the nRF51802:
the panel is driven by the same BEGIN/DATA/END/REFRESH protocol as
`tools/epd_send.py`, whose encoder and BLE client are imported here.

Modes:
  - one-shot (default): render the current track and send it once
  - --watch: poll Spotify every --interval seconds and resend only when the
    track/state fingerprint changes (no duplicate refreshes)
  - --render-only: write spotify_preview.png and spotify_preview_epd.png
    without touching the tag (use this to check the layout first)

Examples:
    tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --render-only
    tools/.venv/bin/python examples/spotify_epd/spotify_epd.py
    tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --watch
    tools/.venv/bin/python examples/spotify_epd/spotify_epd.py --dry-run

Requires: bleak, pillow (see requirements.txt), a playing Spotify desktop app,
and the tag flashed with `./scripts/build.sh epd_ble && ./scripts/flash.sh`.
"""

from __future__ import annotations

import argparse
import asyncio
import hashlib
import sys
from pathlib import Path

from bleak import BleakClient, BleakScanner

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]                      # examples/spotify_epd -> repo root

sys.path.insert(0, str(HERE))
sys.path.insert(0, str(REPO / "tools"))

from render_spotify import (                 # noqa: E402
    HEIGHT,
    WIDTH,
    Track,
    get_spotify_track,
    idle_track,
    render_for,
)

import epd_send                             # noqa: E402

PREVIEW = HERE / "spotify_preview.png"


# --- previews ---------------------------------------------------------------


def _decode_planes(black: bytes, red: bytes):
    from PIL import Image

    img = Image.new("RGB", (WIDTH, HEIGHT), (255, 255, 255))
    px = img.load()
    i = 0
    for y in range(HEIGHT):
        for xb in range(0, WIDTH, 8):
            bw = black[i]
            rd = red[i]
            i += 1
            for bit in range(8):
                x = xb + bit
                if not (rd & (0x80 >> bit)):
                    px[x, y] = (220, 40, 40)
                elif not (bw & (0x80 >> bit)):
                    px[x, y] = (0, 0, 0)
    return img


def save_previews(img, out_path: Path) -> tuple[Path, Path]:
    """Write the human-view render and the exact quantized panel preview."""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    img.save(out_path)

    black, red = epd_send.encode(img)
    quantized = _decode_planes(black, red).rotate(180)
    epd_path = out_path.with_name(out_path.stem + "_epd.png")
    quantized.save(epd_path)
    return out_path, epd_path


# --- BLE --------------------------------------------------------------------


async def push_image(img, name: str, address: str | None, dry_run: bool) -> None:
    black, red = epd_send.encode(img)

    if address:
        client = BleakClient(address, timeout=20)
        print(f"connecting to {address}")
    else:
        device = await BleakScanner.find_device_by_name(name, timeout=20)
        if device is None:
            raise RuntimeError(f"{name!r} not found (is epd_ble flashed and advertising?)")
        print(f"found {device}")
        client = BleakClient(device, timeout=20)

    async with client:
        print(f"connected, MTU {client.mtu_size}")
        link = epd_send.Link(client)
        await link.start()
        await epd_send.send_image(link, black, red, dry_run=dry_run)
        if not dry_run:
            await link.write(bytes([epd_send.OP_SLEEP]))
            await link.wait(epd_send.NT_SLEEP, timeout=5)
            print("panel asleep")


# --- orchestration ----------------------------------------------------------


def _fingerprint(track: Track) -> str:
    blob = "\n".join((track.state, track.name, track.artist,
                      track.album, track.artwork_url))
    return hashlib.sha1(blob.encode("utf-8")).hexdigest()


def _print_track(track: Track) -> None:
    print(f"[info] state={track.state}")
    print(f"[info] track={track.name}")
    print(f"[info] artist={track.artist}")
    print(f"[info] album={track.album}")
    print(f"[info] artwork={track.artwork_url}")


async def update(args: argparse.Namespace, last_fp: str | None, force: bool) -> str | None:
    """Render and (unless --render-only) send the current track once."""
    if args.idle:
        track = idle_track()
    else:
        try:
            track = get_spotify_track()
        except Exception as exc:               # noqa: BLE001
            print(f"[warn] cannot read Spotify: {exc}", file=sys.stderr)
            if not args.once_on_stopped:
                return None
            track = idle_track()

    if track.state == "stopped" and not args.once_on_stopped and not args.idle:
        print("[info] Spotify stopped; skipping (use --once-on-stopped)")
        return None

    fp = _fingerprint(track)
    if fp == last_fp and not force:
        print("[info] unchanged; skipping")
        return fp

    _print_track(track)
    img = render_for(track)

    if args.render_only:
        human, panel = save_previews(img, Path(args.out))
        print(f"[ok] wrote {human}")
        print(f"[ok] wrote {panel}")
        return fp

    await push_image(img, args.name, args.address, args.dry_run)
    return fp


async def run(args: argparse.Namespace) -> int:
    if not args.watch:
        await update(args, last_fp=None, force=True)
        return 0

    print(f"[info] watching Spotify every {args.interval:g}s (Ctrl+C to stop)")
    last_fp = None
    first = True
    while True:
        try:
            fp = await update(args, last_fp=last_fp, force=(first and args.force))
        except Exception as exc:               # noqa: BLE001
            print(f"[warn] update failed: {exc}", file=sys.stderr)
            fp = last_fp
        if fp is not None:
            last_fp = fp
        first = False
        await asyncio.sleep(args.interval)


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Spotify now-playing -> WFT0420CZ15 over BLE",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    ap.add_argument("--name", default="N51802-EPD", help="advertised BLE name")
    ap.add_argument("--address", default=None, help="BLE address (skips scanning)")
    ap.add_argument("--render-only", action="store_true",
                    help="write the preview PNGs only; do not use BLE")
    ap.add_argument("--dry-run", action="store_true",
                    help="stream both planes, then ABORT (no refresh)")
    ap.add_argument("--watch", action="store_true",
                    help="poll Spotify and refresh when the track changes")
    ap.add_argument("--interval", type=float, default=4.0,
                    help="watch poll interval in seconds (default: 4)")
    ap.add_argument("--force", action="store_true",
                    help="send once even if the fingerprint matches the last render")
    ap.add_argument("--once-on-stopped", action="store_true",
                    help="show an idle screen when Spotify is not playing")
    ap.add_argument("--idle", action="store_true",
                    help="render/send the idle screen instead of the current track")
    ap.add_argument("--out", default=str(PREVIEW),
                    help="preview path for --render-only (default: spotify_preview.png)")
    args = ap.parse_args()

    try:
        return asyncio.run(run(args))
    except KeyboardInterrupt:
        print("\n[info] stopped")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
