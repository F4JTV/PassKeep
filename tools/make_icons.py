#!/usr/bin/env python3
"""Renders the application icon (resources/icons/passkeep.svg) for every platform:
the in-app PNG, Linux hicolor icons, the Windows .ico and the Android launcher icons.

Requires rsvg-convert (librsvg2-bin) and Pillow. The results are committed, so building
Passkeep does not need this script."""
import io
import re
import subprocess
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
SVG = ROOT / "resources/icons/passkeep.svg"


def render(svg_text: str, size: int) -> Image.Image:
    png = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size)],
                         input=svg_text.encode(), capture_output=True, check=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGBA")


def main() -> None:
    svg = SVG.read_text()
    # Foreground of the Android adaptive icon: the shield alone, inside the 66/108 safe zone.
    body = re.sub(r'<rect[^>]*/>', '', svg)
    foreground = body.replace('viewBox="0 0 512 512"', 'viewBox="-96 -96 704 704"')

    render(svg, 256).save(ROOT / "resources/icons/passkeep.png")

    for size in (48, 64, 128, 256, 512):
        out = ROOT / f"packaging/linux/icons/hicolor/{size}x{size}/apps/passkeep.png"
        out.parent.mkdir(parents=True, exist_ok=True)
        render(svg, size).save(out)
    scalable = ROOT / "packaging/linux/icons/hicolor/scalable/apps/passkeep.svg"
    scalable.parent.mkdir(parents=True, exist_ok=True)
    scalable.write_text(svg)

    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    big = render(svg, 256)
    big.save(ROOT / "packaging/windows/passkeep.ico", sizes=[(s, s) for s in sizes])

    res = ROOT / "packaging/android/res"
    densities = {"mdpi": 1, "hdpi": 1.5, "xhdpi": 2, "xxhdpi": 3, "xxxhdpi": 4}
    for name, scale in densities.items():
        folder = res / f"mipmap-{name}"
        folder.mkdir(parents=True, exist_ok=True)
        legacy = render(svg, int(48 * scale))
        legacy.save(folder / "ic_launcher.png")
        # Round launchers: the same square icon clipped to a circle.
        # Anti-aliased circle: drawn 4 times larger, then reduced.
        big_mask = Image.new("L", (legacy.size[0] * 4, legacy.size[1] * 4), 0)
        ImageDraw.Draw(big_mask).ellipse((0, 0, big_mask.size[0] - 1, big_mask.size[1] - 1), fill=255)
        mask = big_mask.resize(legacy.size, Image.LANCZOS)
        round_icon = Image.new("RGBA", legacy.size, (0, 0, 0, 0))
        round_icon.paste(render(svg.replace('rx="112"', 'rx="0"'), legacy.size[0]), (0, 0), mask)
        round_icon.save(folder / "ic_launcher_round.png")
        render(foreground, int(108 * scale)).save(folder / "ic_launcher_foreground.png")

    anydpi = res / "mipmap-anydpi-v26"
    anydpi.mkdir(parents=True, exist_ok=True)
    adaptive = """<?xml version="1.0" encoding="utf-8"?>
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@color/ic_launcher_background"/>
    <foreground android:drawable="@mipmap/ic_launcher_foreground"/>
    <monochrome android:drawable="@mipmap/ic_launcher_foreground"/>
</adaptive-icon>
"""
    (anydpi / "ic_launcher.xml").write_text(adaptive)
    (anydpi / "ic_launcher_round.xml").write_text(adaptive)
    values = res / "values"
    values.mkdir(parents=True, exist_ok=True)
    (values / "ic_launcher_background.xml").write_text("""<?xml version="1.0" encoding="utf-8"?>
<resources>
    <color name="ic_launcher_background">#1B4166</color>
</resources>
""")
    (values / "strings.xml").write_text("""<?xml version="1.0" encoding="utf-8"?>
<resources>
    <string name="app_name">Passkeep</string>
</resources>
""")


if __name__ == "__main__":
    main()
