#!/usr/bin/env python3
"""Generate clean-room OpenDM application icon (.ico) and extension PNG icons."""
import math
import os
import struct
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def render_icon_rgba(size: int) -> bytes:
    """Render a crisp anti-aliased blue circle badge with a white download arrow."""
    buf = bytearray(size * size * 4)
    cx = (size - 1) / 2.0
    cy = (size - 1) / 2.0
    r_outer = size * 0.46
    r_inner = size * 0.40

    def mix(c1, c2, t):
        t = max(0.0, min(1.0, t))
        return tuple(int(c1[i] * (1.0 - t) + c2[i] * t + 0.5) for i in range(4))

    for y in range(size):
        for x in range(size):
            # 4x4 supersampling for clean anti-aliased edges on 16x16..128x128
            acc_r = acc_g = acc_b = acc_a = 0.0
            for sy in range(4):
                for sx in range(4):
                    px = x + (sx + 0.5) / 4.0 - 0.5
                    py = y + (sy + 0.5) / 4.0 - 0.5
                    nx = (px - cx) / (size * 0.5)
                    ny = (py - cy) / (size * 0.5)
                    dist = math.hypot(px - cx, py - cy)

                    if dist > r_outer:
                        col = (0, 0, 0, 0)
                    else:
                        # Subtle vertical gradient in deep royal blue -> sky blue
                        gy = max(0.0, min(1.0, (py / size)))
                        bg_top = (36, 132, 235, 255)
                        bg_bot = (13, 79, 175, 255)
                        bg = mix(bg_top, bg_bot, gy)
                        if dist > r_inner:
                            # Soft rim highlight
                            rim = (190, 224, 255, 255)
                            t_rim = (dist - r_inner) / max(1e-5, r_outer - r_inner)
                            col = mix(bg, rim, 0.35 * (1.0 - t_rim))
                        else:
                            col = bg

                        # White download arrow + base tray inside normalized [-1, 1] coords
                        in_shaft = (-0.16 <= nx <= 0.16) and (-0.48 <= ny <= 0.06)
                        in_head = (0.04 <= ny <= 0.44) and (abs(nx) <= (0.44 - ny) * 1.12)
                        in_tray = (-0.46 <= nx <= 0.46) and (0.50 <= ny <= 0.64)
                        if in_shaft or in_head or in_tray:
                            col = (255, 255, 255, 255)

                    acc_r += col[0]
                    acc_g += col[1]
                    acc_b += col[2]
                    acc_a += col[3]

            idx = (y * size + x) * 4
            buf[idx] = int(acc_r / 16.0 + 0.5)
            buf[idx + 1] = int(acc_g / 16.0 + 0.5)
            buf[idx + 2] = int(acc_b / 16.0 + 0.5)
            buf[idx + 3] = int(acc_a / 16.0 + 0.5)
    return bytes(buf)


def write_png(path: str, size: int, rgba: bytes) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw_rows = bytearray()
    stride = size * 4
    for y in range(size):
        raw_rows.append(0)
        raw_rows.extend(rgba[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw_rows), 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def make_ico_dib(size: int, rgba: bytes) -> bytes:
    """Create a 32-bit BGRA DIB with bottom-up scanlines and 1bpp AND mask."""
    # BITMAPINFOHEADER: 40 bytes, height = size * 2 (XOR + AND masks)
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, size * size * 4, 0, 0, 0, 0)
    xor_bits = bytearray()
    for y in range(size - 1, -1, -1):
        for x in range(size):
            i = (y * size + x) * 4
            r, g, b, a = rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]
            xor_bits.extend((b, g, r, a))

    and_stride = ((size + 31) // 32) * 4
    and_bits = bytearray(and_stride * size)
    for y in range(size - 1, -1, -1):
        row_off = (size - 1 - y) * and_stride
        for x in range(size):
            a = rgba[(y * size + x) * 4 + 3]
            if a < 128:
                and_bits[row_off + (x // 8)] |= (1 << (7 - (x % 8)))
    return header + bytes(xor_bits) + bytes(and_bits)


def write_ico(path: str, sizes=(16, 32, 48)) -> None:
    images = []
    for s in sizes:
        rgba = render_icon_rgba(s)
        images.append((s, make_ico_dib(s, rgba)))

    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = bytearray()
    payload = bytearray()
    for s, dib in images:
        w_byte = 0 if s >= 256 else s
        entries.extend(struct.pack("<BBBBHHII", w_byte, w_byte, 0, 0, 1, 32, len(dib), offset))
        payload.extend(dib)
        offset += len(dib)

    with open(path, "wb") as f:
        f.write(header + bytes(entries) + bytes(payload))


def main() -> None:
    os.makedirs(os.path.join(ROOT, "src", "ui"), exist_ok=True)
    os.makedirs(os.path.join(ROOT, "extension", "icons"), exist_ok=True)

    write_ico(os.path.join(ROOT, "src", "ui", "app.ico"), (16, 32, 48))
    for s in (16, 48, 128):
        rgba = render_icon_rgba(s)
        write_png(os.path.join(ROOT, "extension", "icons", f"icon{s}.png"), s, rgba)
    print("Generated app.ico and extension PNG icons successfully.")


if __name__ == "__main__":
    main()
