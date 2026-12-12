#!/usr/bin/env python3
"""Send a 400x300 three-colour image to the WFT0420CZ15 tag over BLE.

The firmware (firmware/apps/epd_ble.c) has no framebuffer: every BLE write is
pushed straight into the panel controller's RAM. This script encodes the image
into the two 15000-byte planes, rotates it 180 degrees (the panel is mounted
upside down relative to its RAM addressing), and streams it.

Protocol (all writes to 62750002-d828-918d-fb46-b6c11c675aec):

    0x01 STATUS
    0x02 BEGIN <plane> <len_lo> <len_hi>     plane 0 = black, 1 = red
    0x03 DATA <up to 19 bytes>
    0x04 END
    0x05 REFRESH
    0x06 SLEEP
    0x07 ABORT

Replies are 8-byte notifications: 0x81 status, 0x82 begin, 0x84 end,
0x85 refresh, 0x86 sleep, 0x87 abort.

Examples:
    tools/.venv/bin/python tools/epd_send.py --test
    tools/.venv/bin/python tools/epd_send.py poster.png
    tools/.venv/bin/python tools/epd_send.py --name N51802-EPD photo.jpg

Requires: bleak, pillow (see docs/ble-bringup.md).
"""

import argparse
import asyncio
import sys
import time

from bleak import BleakClient, BleakScanner
from PIL import Image, ImageOps

SERVICE_UUID = "62750001-d828-918d-fb46-b6c11c675aec"
CHAR_UUID = "62750002-d828-918d-fb46-b6c11c675aec"

WIDTH = 400
HEIGHT = 300
PLANE_BYTES = (WIDTH // 8) * HEIGHT

OP_STATUS = 0x01
OP_BEGIN = 0x02
OP_DATA = 0x03
OP_END = 0x04
OP_REFRESH = 0x05
OP_SLEEP = 0x06
OP_ABORT = 0x07

NT_STATUS = 0x81
NT_BEGIN = 0x82
NT_END = 0x84
NT_REFRESH = 0x85
NT_SLEEP = 0x86
NT_ABORT = 0x87

# ATT MTU is 23 on S130 2.0.1 (no MTU exchange): 20-byte write including the op.
CHUNK = 19

BAYER4 = (
    (0, 8, 2, 10),
    (12, 4, 14, 6),
    (3, 11, 1, 9),
    (15, 7, 13, 5),
)


def classify(r, g, b, dither, x, y):
    """Return 'black', 'red' or 'white' for one pixel."""
    if r > 110 and r > g + 45 and r > b + 45:
        return "red"

    luma = 0.299 * r + 0.587 * g + 0.114 * b
    if dither:
        # Ordered dithering: 0..15 threshold levels spread over 0..255. The
        # panel only has black and white, so greys become dot patterns.
        threshold = (BAYER4[y % 4][x % 4] + 0.5) * (255.0 / 16.0)
    else:
        threshold = 110
    return "black" if luma < threshold else "white"


def encode(img):
    """Image -> (black_plane, red_plane), already rotated for the panel."""
    img = ImageOps.exif_transpose(img).convert("RGB")
    img = ImageOps.fit(img, (WIDTH, HEIGHT), method=Image.LANCZOS)
    img = img.rotate(180)
    px = img.load()

    black = bytearray(PLANE_BYTES)
    red = bytearray(PLANE_BYTES)
    idx = 0

    for y in range(HEIGHT):
        for x in range(0, WIDTH, 8):
            bw = 0
            rd = 0
            for i in range(8):
                r, g, b = px[x + i, y]
                c = classify(r, g, b, True, x + i, y)
                if c != "black":
                    bw |= 0x80 >> i
                if c == "red":
                    rd |= 0x80 >> i
            black[idx] = bw
            red[idx] = (~rd) & 0xFF      # wire format: 0 = red
            idx += 1

    return bytes(black), bytes(red)


def test_image():
    img = Image.new("RGB", (WIDTH, HEIGHT), "white")
    px = img.load()

    for y in range(HEIGHT):
        for x in range(WIDTH):
            if 20 <= x < 180 and 20 <= y < 140:
                px[x, y] = (0, 0, 0)
            elif 220 <= x < 380 and 20 <= y < 140:
                px[x, y] = (255, 0, 0)
            elif 20 <= y < 280 and 20 <= x < 140:
                px[x, y] = (255, 0, 0) if ((x // 20) + (y // 20)) % 2 else (0, 0, 0)
            elif 200 <= x < 380 and 160 <= y < 280:
                px[x, y] = (0, 0, 0) if (x + y) % 40 < 20 else (255, 255, 255)
    return img


class Link:
    def __init__(self, client):
        self.client = client
        self.events = asyncio.Queue()

    def _on_notify(self, _sender, data):
        self.events.put_nowait(bytes(data))

    async def start(self):
        await self.client.start_notify(CHAR_UUID, self._on_notify)

    async def write(self, payload, response=True):
        await self.client.write_gatt_char(CHAR_UUID, payload, response=response)

    async def wait(self, opcode, timeout):
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"no 0x{opcode:02x} notification in {timeout}s")
            data = await asyncio.wait_for(self.events.get(), timeout=remaining)
            if data and data[0] == opcode:
                return data


async def send_image(link, black, red, dry_run=False):
    total = len(black) + len(red)
    sent = 0
    t0 = time.monotonic()

    await link.write(bytes([OP_STATUS]))
    st = await link.wait(NT_STATUS, timeout=3)
    print(f"status before: state={st[1]} err={st[2]} planes={st[3] & 3} "
          f"panel_on={st[7]}")

    for plane, data in ((0, black), (1, red)):
        await link.write(bytes([OP_BEGIN, plane, len(data) & 0xFF,
                                len(data) >> 8]))
        ack = await link.wait(NT_BEGIN, timeout=8)
        if ack[2] != 0:
            raise RuntimeError(f"BEGIN plane {plane} rejected: rc={ack[2]}")

        for off in range(0, len(data), CHUNK):
            chunk = data[off:off + CHUNK]
            await link.write(bytes([OP_DATA]) + chunk)
            sent += len(chunk)
            if off % (CHUNK * 40) == 0:
                elapsed = time.monotonic() - t0
                rate = sent / elapsed if elapsed else 0
                print(f"\r  plane {plane}: {sent}/{total} B "
                      f"({100.0 * sent / total:5.1f}%) {rate:6.0f} B/s",
                      end="", flush=True)

        await link.write(bytes([OP_END]))
        ack = await link.wait(NT_END, timeout=5)
        if ack[2] != 0:
            raise RuntimeError(f"END plane {plane} rc={ack[2]}")

    elapsed = time.monotonic() - t0
    print(f"\r  {sent}/{total} B in {elapsed:.1f}s "
          f"({sent / elapsed:.0f} B/s)")

    if dry_run:
        await link.write(bytes([OP_ABORT]))
        print("dry run: aborted without refresh")
        return

    t_refresh = time.monotonic()
    await link.write(bytes([OP_REFRESH]))
    ack = await link.wait(NT_REFRESH, timeout=35)
    host_ms = 1000 * (time.monotonic() - t_refresh)
    if ack[1] != 0:
        raise RuntimeError(f"REFRESH rc={ack[1]}")
    duration = ack[3] | (ack[4] << 8)
    print(f"refresh: {duration} ms (firmware), host saw {host_ms:.0f} ms"
          f"{' (BUSY fallback)' if ack[2] else ''}")


async def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", nargs="?", help="PNG/JPEG to display")
    ap.add_argument("--test", action="store_true",
                    help="send a generated three-colour test pattern")
    ap.add_argument("--name", default="N51802-EPD", help="advertised name")
    ap.add_argument("--dry-run", action="store_true",
                    help="stream both planes but do not refresh")
    args = ap.parse_args()

    if not args.test and not args.image:
        ap.error("give an image path or --test")

    if args.test:
        img = test_image()
    else:
        img = Image.open(args.image)

    print("encoding ...")
    t0 = time.monotonic()
    black, red = encode(img)
    print(f"encoded in {time.monotonic() - t0:.2f}s")

    dev = await BleakScanner.find_device_by_name(args.name, timeout=20)
    if dev is None:
        print(f"{args.name!r} not found", file=sys.stderr)
        return 1
    print(f"found {dev}")

    async with BleakClient(dev, timeout=20) as client:
        print(f"connected, MTU {client.mtu_size}")
        uuids = {str(s.uuid).lower() for s in client.services}
        if SERVICE_UUID not in uuids:
            print(f"warning: {SERVICE_UUID} not in the GATT table "
                  f"(services={sorted(uuids)}); macOS may be caching the old "
                  f"database", file=sys.stderr)
        link = Link(client)
        await link.start()
        await send_image(link, black, red, dry_run=args.dry_run)
        if not args.dry_run:
            await link.write(bytes([OP_SLEEP]))
            await link.wait(NT_SLEEP, timeout=5)
            print("panel asleep")
    return 0


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
