#!/usr/bin/env python3
"""Makes the QR code images of tests/data, read by tests/tst_qrreader.cpp: a web page
screenshot, dark mode, a photo of a screen (rotation, perspective, blur, noise, JPEG), a
transparent PNG, tiny modules, a mirrored code, and codes that are not two-factor keys. Also
writes a Google Authenticator export in two QR codes (ga_export_1.png, ga_export_2.png) and
prints its addresses, used by tests/tst_googlemigration.cpp.

Requires the qrcode and Pillow packages. The results are committed, so the tests do not need
this script."""
import base64
import random
import urllib.parse
from pathlib import Path

import qrcode
from PIL import Image, ImageDraw, ImageFilter, ImageOps

OUT = Path(__file__).resolve().parent.parent / "tests/data"
KEY = "otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example"


# --- Google Authenticator export (Protocol Buffers written by hand) ------------------------------

def varint(n: int) -> bytes:
    out = b""
    while True:
        byte = n & 0x7F
        n >>= 7
        out += bytes([byte | (0x80 if n else 0)])
        if not n:
            return out


def field(number: int, value) -> bytes:
    if isinstance(value, int):
        return varint(number << 3) + varint(value)
    if isinstance(value, str):
        value = value.encode()
    return varint(number << 3 | 2) + varint(len(value)) + value


def account(secret: bytes, name: str, issuer: str = "", algorithm: int = 1, digits: int = 1,
            otp_type: int = 2, counter: int = 0) -> bytes:
    out = field(1, secret) + field(2, name)
    if issuer:
        out += field(3, issuer)
    out += field(4, algorithm) + field(5, digits) + field(6, otp_type)
    if counter:
        out += field(7, counter)
    return out


def migration(accounts, size: int, index: int, batch_id: int) -> str:
    payload = b"".join(field(1, a) for a in accounts)
    # version 1, then the batch fields; a fixed32 field (wire type 5) that readers must skip.
    payload += field(2, 1) + field(3, size) + field(4, index) + field(5, batch_id) + varint(9 << 3 | 5) + b"\x01\x02\x03\x04"
    data = urllib.parse.quote(base64.b64encode(payload).decode(), safe="")
    return "otpauth-migration://offline?data=" + data


GA_BATCHES = [
    migration([
        account(b"Hello!\xde\xad\xbe\xef", "alice@google.com", "Example"),
        account(b"12345678901234567890", "GitHub:f4jtv-dev", "GitHub"),
        account(b"12345678901234567890123456789012", "bob", algorithm=2, digits=2),
    ], 2, 0, 12345),
    migration([
        account(b"12345678901234567890", "vpn", "Corp", otp_type=1, counter=5),
        account(b"12345678901234567890", "old", "Legacy", algorithm=4),
        account(b"radio-key-0123>>>>>>", "Forum radio:radioamateur"),
    ], 2, 1, 12345),
]


def code(text: str, box: int = 6, border: int = 4) -> Image.Image:
    qr = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, box_size=box, border=border)
    qr.add_data(text)
    qr.make(fit=True)
    return qr.make_image(fill_color="black", back_color="white").convert("L")


def page(size, qr: Image.Image, at) -> Image.Image:
    """A light page with lines of "text" around the code."""
    img = Image.new("L", size, 246)
    draw = ImageDraw.Draw(img)
    rng = random.Random(7)
    draw.rectangle([0, 0, size[0], 56], fill=40)               # title bar
    for y in range(90, size[1] - 20, 28):
        x = 40
        while x < size[0] - 80:
            w = rng.randint(30, 120)
            draw.rectangle([x, y, x + w, y + 10], fill=rng.randint(90, 170))
            x += w + rng.randint(8, 20)
    draw.rectangle([at[0] - 20, at[1] - 20, at[0] + qr.width + 20, at[1] + qr.height + 20], fill=255)
    img.paste(qr, at)
    return img


def perspective(img: Image.Image, src, dst) -> Image.Image:
    """Maps the points src of the result to dst in img (8 coefficients, as Pillow expects)."""
    import numpy as np
    a = []
    b = []
    for (x, y), (u, v) in zip(src, dst):
        a.append([x, y, 1, 0, 0, 0, -u * x, -u * y])
        a.append([0, 0, 0, x, y, 1, -v * x, -v * y])
        b += [u, v]
    coeffs = np.linalg.solve(np.array(a, float), np.array(b, float))
    return img.transform(img.size, Image.PERSPECTIVE, tuple(coeffs), Image.BICUBIC, fillcolor=60)


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)

    page((1600, 900), code(KEY, box=5), (980, 300)).save(OUT / "qr_screenshot.png")

    dark = ImageOps.invert(code(KEY, box=5))
    canvas = Image.new("L", (640, 420), 30)
    canvas.paste(dark, (140, 30))
    canvas.save(OUT / "qr_dark.png")

    # Photo of a screen: rotation, perspective, uneven light, blur, noise, JPEG.
    photo = page((1280, 720), code(KEY, box=7), (420, 120))
    photo = photo.rotate(17, resample=Image.BICUBIC, expand=False, fillcolor=60)
    w, h = photo.size
    photo = perspective(photo, [(0, 0), (w, 0), (w, h), (0, h)],
                        [(60, 30), (w - 20, 0), (w - 90, h - 10), (10, h - 40)])
    light = Image.linear_gradient("L").resize(photo.size).rotate(90)
    photo = Image.blend(photo, light, 0.25).filter(ImageFilter.GaussianBlur(1.2))
    rng = random.Random(3)
    px = photo.load()
    for _ in range(60000):
        x, y = rng.randrange(w), rng.randrange(h)
        px[x, y] = max(0, min(255, px[x, y] + rng.randint(-40, 40)))
    photo.convert("RGB").save(OUT / "qr_photo.jpg", quality=70)

    rgba = Image.new("RGBA", (300, 300), (0, 0, 0, 0))
    mask = ImageOps.invert(code(KEY, box=5, border=1).resize((260, 260), Image.NEAREST))
    rgba.paste((0, 0, 0, 255), (20, 20), mask)
    rgba.save(OUT / "qr_transparent.png")

    small = Image.new("L", (300, 300), 255)
    small.paste(code(KEY, box=2), (40, 40))
    small.save(OUT / "qr_small.png")

    ImageOps.mirror(code(KEY, box=5)).save(OUT / "qr_mirrored.png")

    code("https://www.example.com/aide").save(OUT / "qr_url.png")
    code("otpauth://hotp/Example:alice?secret=JBSWY3DPEHPK3PXP&counter=3").save(OUT / "qr_hotp.png")
    Image.new("L", (400, 300), 200).save(OUT / "no_qr.png")

    for i, uri in enumerate(GA_BATCHES, 1):
        code(uri, box=5).save(OUT / f"ga_export_{i}.png")
        print(uri)


if __name__ == "__main__":
    main()
