#!/usr/bin/env python3
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"


def font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    names = (
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf" if bold
        else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "C:/Windows/Fonts/segoeuib.ttf" if bold else "C:/Windows/Fonts/segoeui.ttf",
    )
    for name in names:
        if Path(name).is_file():
            return ImageFont.truetype(name, size=size)
    return ImageFont.load_default()


def gradient(size, top, bottom):
    image = Image.new("RGBA", size)
    pixels = image.load()
    for y in range(size[1]):
        amount = y / max(size[1] - 1, 1)
        for x in range(size[0]):
            glow = max(0, 1 - (((x / size[0]) - 0.72) ** 2) * 2)
            pixels[x, y] = tuple(
                int(top[channel] * (1 - amount) + bottom[channel] * amount + glow * 12)
                for channel in range(3)
            ) + (255,)
    return image


def cube(draw, top, left, right, front, outline):
    draw.polygon([top[0], top[1], top[2], top[3]], fill=(101, 224, 191, 255))
    draw.polygon([left[0], left[1], left[2], left[3]], fill=(35, 139, 120, 255))
    draw.polygon([right[0], right[1], right[2], right[3]], fill=(29, 95, 98, 255))
    draw.polygon([front[0], front[1], front[2], front[3]], fill=(47, 168, 145, 255))
    for points in (top, left, right, front):
        draw.line(points + [points[0]], fill=outline, width=2, joint="curve")


def make_icon():
    scale = 8
    size = 48
    image = gradient((size * scale, size * scale), (21, 38, 58), (8, 20, 34))
    draw = ImageDraw.Draw(image)
    s = scale

    draw.rounded_rectangle(
        (4 * s, 4 * s, 44 * s, 44 * s),
        radius=9 * s,
        fill=(26, 58, 73, 255),
        outline=(79, 220, 170, 255),
        width=2 * s,
    )
    draw.polygon(
        [(24 * s, 8 * s), (39 * s, 15 * s), (24 * s, 22 * s), (9 * s, 15 * s)],
        fill=(119, 233, 194, 255),
    )
    draw.polygon(
        [(9 * s, 15 * s), (24 * s, 22 * s), (24 * s, 38 * s), (9 * s, 31 * s)],
        fill=(31, 139, 119, 255),
    )
    draw.polygon(
        [(24 * s, 22 * s), (39 * s, 15 * s), (39 * s, 31 * s), (24 * s, 38 * s)],
        fill=(21, 94, 95, 255),
    )
    draw.line(
        [(24 * s, 22 * s), (24 * s, 38 * s)],
        fill=(181, 249, 225, 255),
        width=1 * s,
    )
    draw.rounded_rectangle(
        (15 * s, 25 * s, 33 * s, 34 * s),
        radius=2 * s,
        fill=(239, 250, 247, 255),
    )
    draw.ellipse((18 * s, 27 * s, 21 * s, 30 * s), fill=(79, 220, 170, 255))
    draw.rounded_rectangle((23 * s, 27 * s, 30 * s, 29 * s), radius=1 * s, fill=(67, 94, 106, 255))
    image = image.resize((size, size), Image.Resampling.LANCZOS)
    image.save(ASSETS / "icon.png")


def make_banner():
    scale = 3
    size = (256, 128)
    image = gradient((size[0] * scale, size[1] * scale), (24, 44, 68), (8, 20, 34))
    draw = ImageDraw.Draw(image)
    s = scale

    for x in range(-128, 256, 32):
        draw.line((x * s, 128 * s, (x + 128) * s, 0), fill=(38, 74, 92, 130), width=1)
    for y in range(76, 128, 12):
        draw.line((0, y * s, 256 * s, y * s), fill=(38, 74, 92, 120), width=1)

    shadow = Image.new("RGBA", image.size)
    shadow_draw = ImageDraw.Draw(shadow)
    shadow_draw.ellipse((153 * s, 96 * s, 232 * s, 116 * s), fill=(0, 0, 0, 110))
    shadow = shadow.filter(__import__("PIL.ImageFilter").ImageFilter.GaussianBlur(5 * s))
    image.alpha_composite(shadow)
    draw = ImageDraw.Draw(image)

    top = [(174*s, 18*s), (226*s, 35*s), (201*s, 49*s), (149*s, 32*s)]
    left = [(149*s, 32*s), (201*s, 49*s), (201*s, 91*s), (149*s, 74*s)]
    right = [(201*s, 49*s), (226*s, 35*s), (226*s, 77*s), (201*s, 91*s)]
    front = [(149*s, 74*s), (201*s, 91*s), (201*s, 104*s), (149*s, 87*s)]
    cube(draw, top, left, right, front, (119, 233, 194, 255))

    draw.polygon(
        [(160*s, 49*s), (192*s, 59*s), (192*s, 76*s), (160*s, 66*s)],
        fill=(235, 248, 244, 255),
    )
    draw.rounded_rectangle((166*s, 54*s, 187*s, 61*s), radius=2*s, fill=(79, 220, 170, 255))
    draw.rounded_rectangle((166*s, 63*s, 187*s, 68*s), radius=2*s, fill=(35, 139, 120, 255))
    draw.polygon(
        [(204*s, 57*s), (218*s, 49*s), (218*s, 69*s), (204*s, 77*s)],
        fill=(22, 79, 85, 255),
    )

    title = font(22 * s, bold=True)
    subtitle = font(8 * s, bold=True)
    draw.text((17*s, 24*s), "GH", font=title, fill=(79, 220, 170, 255))
    draw.text((17*s, 52*s), "APP STORE", font=font(14*s, bold=True), fill=(239, 248, 251, 255))
    draw.text((18*s, 77*s), "HOMEBREW RELEASES", font=subtitle, fill=(154, 181, 196, 255))
    draw.rounded_rectangle((18*s, 91*s, 123*s, 94*s), radius=2*s, fill=(79, 220, 170, 255))

    image = image.resize(size, Image.Resampling.LANCZOS)
    image.save(ASSETS / "banner.png")


if __name__ == "__main__":
    ASSETS.mkdir(parents=True, exist_ok=True)
    make_icon()
    make_banner()
