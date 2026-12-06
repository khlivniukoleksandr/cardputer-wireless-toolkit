#!/usr/bin/env python3
"""Offline map for Device Analyzer: downloads OpenTopoMap tiles for an area and writes them
to the SD card as ready-to-draw RGB565 tiles (/DeviceAnalyzer/map/Z/X/Y.565).

    python3 tools/map_tiles.py --sd /media/$USER/SDCARD --lat 50.45 --lon 30.52 --radius 3 --zoom 12-16
    python3 tools/map_tiles.py --sd /media/$USER/SDCARD --bbox 50.40,30.40,50.50,30.65 --zoom 10-14

Tiles: (c) OpenStreetMap contributors, SRTM | style (c) OpenTopoMap (CC-BY-SA).
OpenTopoMap is run by volunteers: keep areas small, the script is rate limited and refuses
more than --max tiles. Already present tiles are skipped. Only the Python standard library is used.
"""
import argparse
import math
import os
import struct
import sys
import time
import urllib.request
import zlib

UA = "DeviceAnalyzer-map-tool/1.0 (M5Stack Cardputer offline map)"


def tile_xy(lat, lon, z):
    n = 2 ** z
    x = int((lon + 180) / 360 * n)
    s = math.sin(math.radians(lat))
    y = int((0.5 - math.log((1 + s) / (1 - s)) / (4 * math.pi)) * n)
    return min(max(x, 0), n - 1), min(max(y, 0), n - 1)


def decode_png(data):
    """Minimal PNG decoder (non-interlaced, 8-bit RGB/RGBA/grey, or palette 1-8 bit) -> list of (r,g,b) rows."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, plte, trns = 8, b"", None, None
    while pos < len(data):
        ln, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if typ == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", body)
        elif typ == b"PLTE":
            plte = [tuple(body[i:i + 3]) for i in range(0, len(body), 3)]
        elif typ == b"tRNS":
            trns = body
        elif typ == b"IDAT":
            idat += body
        elif typ == b"IEND":
            break
    if inter:
        raise ValueError("interlaced PNG")
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    if ctype != 3 and depth != 8:
        raise ValueError("unsupported bit depth")
    bpp = max(1, chans * depth // 8)
    stride = (w * chans * depth + 7) // 8
    raw = zlib.decompress(idat)
    prev = bytearray(stride)
    rows = []
    p = 0
    for _ in range(h):
        f = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        prev = line
        px = []
        if ctype == 3:
            per = 8 // depth
            mask = (1 << depth) - 1
            for x in range(w):
                byte = line[x // per]
                idx = (byte >> (8 - depth * (x % per + 1))) & mask
                r, g, bl = plte[idx]
                al = trns[idx] if trns and idx < len(trns) else 255
                px.append((r, g, bl, al))
        else:
            for x in range(w):
                v = line[x * chans:(x + 1) * chans]
                if ctype == 0:
                    px.append((v[0], v[0], v[0], 255))
                elif ctype == 4:
                    px.append((v[0], v[0], v[0], v[1]))
                elif ctype == 2:
                    px.append((v[0], v[1], v[2], 255))
                else:
                    px.append((v[0], v[1], v[2], v[3]))
        rows.append(px)
    return w, h, rows


def to565(rows):
    out = bytearray()
    for row in rows:
        for r, g, b, a in row:
            if a < 255:  # прозоре — на білому, як у прошивці
                r = (r * a + 255 * (255 - a)) // 255
                g = (g * a + 255 * (255 - a)) // 255
                b = (b * a + 255 * (255 - a)) // 255
            v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            out += bytes((v >> 8, v & 255))
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sd", required=True, help="SD card mount point (or any output folder)")
    ap.add_argument("--lat", type=float)
    ap.add_argument("--lon", type=float)
    ap.add_argument("--radius", type=float, default=2.0, help="km around --lat/--lon (default 2)")
    ap.add_argument("--bbox", help="minlat,minlon,maxlat,maxlon instead of --lat/--lon")
    ap.add_argument("--zoom", default="12-16", help="zoom range, e.g. 10-16 (max 17)")
    ap.add_argument("--max", type=int, default=3000, help="refuse bigger downloads (default 3000 tiles)")
    ap.add_argument("--delay", type=float, default=0.5, help="seconds between requests")
    ap.add_argument("--keep-png", action="store_true", help="store .png and let the Cardputer convert them")
    ap.add_argument("--yes", action="store_true", help="do not ask for confirmation")
    a = ap.parse_args()

    if a.bbox:
        la0, lo0, la1, lo1 = map(float, a.bbox.split(","))
    elif a.lat is not None and a.lon is not None:
        dlat = a.radius / 111.32
        dlon = a.radius / (111.32 * math.cos(math.radians(a.lat)))
        la0, la1, lo0, lo1 = a.lat - dlat, a.lat + dlat, a.lon - dlon, a.lon + dlon
    else:
        ap.error("give --lat/--lon or --bbox")
    z0, _, z1 = a.zoom.partition("-")
    z0, z1 = int(z0), int(z1 or z0)
    if not (0 <= z0 <= z1 <= 17):
        ap.error("zoom must be within 0-17")

    tiles = []
    for z in range(z0, z1 + 1):
        x0, y0 = tile_xy(la1, lo0, z)
        x1, y1 = tile_xy(la0, lo1, z)
        tiles += [(z, x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)]
    root = os.path.join(a.sd, "DeviceAnalyzer", "map")
    todo = [t for t in tiles
            if not os.path.exists(os.path.join(root, *map(str, t)) + ".565")
            and not os.path.exists(os.path.join(root, *map(str, t)) + ".png")]
    print(f"{len(tiles)} tiles in area, {len(todo)} to download, ~{len(todo) * (25 if a.keep_png else 128) / 1024:.1f} MB")
    if len(todo) > a.max:
        sys.exit(f"Too many tiles (> {a.max}): make the area or zoom range smaller, or raise --max.")
    if todo and not a.yes and input("Continue? [y/N] ").strip().lower() != "y":
        return
    ok = fail = 0
    for i, (z, x, y) in enumerate(todo, 1):
        url = f"https://{'abc'[(x + y) % 3]}.tile.opentopomap.org/{z}/{x}/{y}.png"
        base = os.path.join(root, str(z), str(x), str(y))
        os.makedirs(os.path.dirname(base), exist_ok=True)
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA})
            data = urllib.request.urlopen(req, timeout=20).read()
            if a.keep_png:
                open(base + ".png", "wb").write(data)
            else:
                w, h, rows = decode_png(data)
                if (w, h) != (256, 256):
                    raise ValueError("unexpected tile size")
                open(base + ".565.tmp", "wb").write(to565(rows))
                os.replace(base + ".565.tmp", base + ".565")
            ok += 1
        except Exception as e:  # noqa: BLE001 — продовжуємо з іншими тайлами
            fail += 1
            print(f"\n  {z}/{x}/{y}: {e}")
        print(f"\r{i}/{len(todo)}  ok {ok}  failed {fail}", end="", flush=True)
        time.sleep(a.delay)
    print(f"\nDone: {ok} tiles in {root}")


if __name__ == "__main__":
    main()
