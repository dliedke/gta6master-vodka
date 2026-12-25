"""Build assets/gta6trainer.ico: the source game icon with a small "trainer" badge.

Usage: python tools/make_trainer_icon.py <source.ico> [output.ico]
Requires Pillow. Each frame keeps the source artwork; a red notification-style
badge with a white "T" is drawn in the bottom-right corner (supersampled for
clean edges at 16 px).
"""

import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

SIZES = (64, 48, 32, 24, 16)
SUPERSAMPLE = 8
BADGE_RED = (229, 57, 53, 255)
WHITE = (255, 255, 255, 255)


def load_frames(path: Path) -> dict[int, Image.Image]:
    icon = Image.open(path)
    frames = {}
    for size in sorted(icon.info.get("sizes", {icon.size}), reverse=True):
        frames[size[0]] = icon.ico.getimage(size).convert("RGBA")
    return frames


def source_for(frames: dict[int, Image.Image], size: int) -> Image.Image:
    if size in frames:
        return frames[size].copy()
    larger = min((s for s in frames if s > size), default=max(frames))
    return frames[larger].resize((size, size), Image.LANCZOS)


def badge_layer(size: int) -> Image.Image:
    big = size * SUPERSAMPLE
    layer = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    diameter = big * (0.56 if size <= 24 else 0.5)
    left = big - diameter
    top = big - diameter
    ring = max(SUPERSAMPLE, diameter * 0.09)
    draw.ellipse((left, top, big - 1, big - 1), fill=WHITE)
    draw.ellipse((left + ring, top + ring, big - 1 - ring, big - 1 - ring), fill=BADGE_RED)
    font = ImageFont.truetype("C:/Windows/Fonts/arialbd.ttf", int(diameter * 0.66))
    centre = (left + diameter / 2, top + diameter / 2 + diameter * 0.02)
    draw.text(centre, "T", font=font, fill=WHITE, anchor="mm")
    return layer.resize((size, size), Image.LANCZOS)


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    source = Path(sys.argv[1])
    output = Path(sys.argv[2]) if len(sys.argv) > 2 else \
        Path(__file__).resolve().parent.parent / "assets" / "gta6trainer.ico"
    frames = load_frames(source)
    images = []
    for size in SIZES:
        frame = source_for(frames, size)
        frame.alpha_composite(badge_layer(size))
        images.append(frame)
    output.parent.mkdir(parents=True, exist_ok=True)
    images[0].save(output, format="ICO", sizes=[(s, s) for s in SIZES], append_images=images[1:])
    print(f"Wrote {output} ({', '.join(str(s) for s in SIZES)} px)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
