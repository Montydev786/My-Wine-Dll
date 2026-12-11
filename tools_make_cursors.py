#!/usr/bin/env python3
"""Generates the animated 'busy' (ocr_wait.ani) and 'working in background' (ocr_appstarting.ani) cursors.
Original artwork: a rotating dot spinner. Requires Pillow."""
import struct, math, sys, os
from PIL import Image, ImageDraw

S = 8            # supersampling
N = 32           # cursor size
FRAMES = 12

def spinner(draw, cx, cy, rad, dots, head, dot_r, accent=(0, 120, 212)):
    for k in range(dots):
        i = (head - k) % dots                     # dot k steps behind the head
        ang = 2 * math.pi * i / dots - math.pi / 2
        x = cx + rad * math.cos(ang); y = cy + rad * math.sin(ang)
        f = 1.0 - k / dots
        r = dot_r * (0.45 + 0.55 * f)
        a = int(255 * (0.18 + 0.82 * f))
        # light halo so it is visible on dark and light backgrounds
        draw.ellipse((x - r - 1.6, y - r - 1.6, x + r + 1.6, y + r + 1.6), fill=(255, 255, 255, int(a * 0.9)))
        draw.ellipse((x - r, y - r, x + r, y + r), fill=accent + (a,))

def frame_wait(i):
    im = Image.new("RGBA", (N * S, N * S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    spinner(d, 16 * S, 16 * S, 10.5 * S, FRAMES, i, 3.4 * S)
    return im.resize((N, N), Image.LANCZOS), (16, 16)

def frame_appstarting(i):
    im = Image.new("RGBA", (N * S, N * S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    pts = [(1, 1), (1, 19), (5.2, 15.2), (8.2, 22), (11.2, 20.7), (8.3, 14.1), (13.6, 14.1)]
    pts = [(x * S, y * S) for x, y in pts]
    d.polygon(pts, fill=(255, 255, 255, 255), outline=(0, 0, 0, 255))
    d.line(pts + [pts[0]], fill=(0, 0, 0, 255), width=int(1.4 * S), joint="curve")
    spinner(d, 23 * S, 23 * S, 6.2 * S, 8, i % 8, 2.0 * S)
    return im.resize((N, N), Image.LANCZOS), (1, 1)

def cur_bytes(img, hot):
    px = img.load()
    xor = b""
    for y in range(N - 1, -1, -1):
        for x in range(N):
            r, g, b, a = px[x, y]
            xor += bytes((b, g, r, a))
    andm = b"\x00" * (4 * N)
    hdr = struct.pack("<IiiHHIIiiII", 40, N, N * 2, 1, 32, 0, len(xor) + len(andm), 0, 0, 0, 0)
    body = hdr + xor + andm
    entry = struct.pack("<BBBBHHII", N, N, 0, 0, hot[0], hot[1], len(body), 22)
    return struct.pack("<HHH", 0, 2, 1) + entry + body

def chunk(tag, data):
    out = tag + struct.pack("<I", len(data)) + data
    return out + (b"\x00" if len(data) & 1 else b"")

def make_ani(path, framefn, count, jif, title):
    frames = b""
    for i in range(count):
        img, hot = framefn(i)
        frames += chunk(b"icon", cur_bytes(img, hot))
    info = b"INFO" + chunk(b"INAM", title.encode() + b"\x00") + chunk(b"IART", b"ModernUI\x00")
    anih = struct.pack("<IIIIIIIII", 36, count, count, 0, 0, 0, 0, jif, 1)
    body = b"ACON" + chunk(b"LIST", info) + chunk(b"anih", anih) + chunk(b"LIST", b"fram" + frames)
    open(path, "wb").write(b"RIFF" + struct.pack("<I", len(body)) + body)

if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "src_user32/resources"
    os.makedirs(out, exist_ok=True)
    make_ani(os.path.join(out, "ocr_wait.ani"), frame_wait, FRAMES, 4, "ModernUI busy")
    make_ani(os.path.join(out, "ocr_appstarting.ani"), frame_appstarting, 8, 5, "ModernUI working in background")
    print("ok")
