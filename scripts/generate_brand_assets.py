#!/usr/bin/env python3
from pathlib import Path

from PIL import Image, ImageDraw


ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"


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


def make_icon():
    scale = 6
    size = 48
    image = gradient((size * scale, size * scale), (29, 57, 82), (8, 20, 36))
    draw = ImageDraw.Draw(image)
    s = scale

    draw.rounded_rectangle(
        (2*s, 2*s, 46*s, 46*s),
        radius=10*s,
        fill=(13, 30, 48, 255),
        outline=(94, 224, 185, 255),
        width=s,
    )

    # Upper display housing and glass.
    draw.rounded_rectangle(
        (10*s, 5*s, 38*s, 26*s),
        radius=4*s,
        fill=(76, 207, 174, 255),
        outline=(181, 250, 222, 255),
        width=s,
    )
    draw.rounded_rectangle(
        (13*s, 8*s, 35*s, 23*s),
        radius=2*s,
        fill=(8, 26, 43, 255),
    )

    # Four bright app tiles make the store readable at icon size.
    tiles = [
        (15, 10, (83, 224, 177, 255)),
        (25, 10, (255, 197, 91, 255)),
        (15, 17, (112, 181, 255, 255)),
        (25, 17, (239, 124, 160, 255)),
    ]
    for x, y, color in tiles:
        draw.rounded_rectangle(
            (x*s, y*s, (x+7)*s, (y+5)*s),
            radius=s,
            fill=color,
        )
        draw.line(
            ((x+2)*s, (y+2)*s, (x+5)*s, (y+2)*s),
            fill=(255, 255, 255, 225),
            width=s,
        )

    # Hinge and lower control deck.
    draw.rounded_rectangle(
        (8*s, 26*s, 40*s, 29*s),
        radius=s,
        fill=(38, 132, 125, 255),
    )
    draw.rounded_rectangle(
        (7*s, 28*s, 41*s, 41*s),
        radius=4*s,
        fill=(34, 111, 111, 255),
        outline=(77, 193, 165, 255),
        width=s,
    )
    draw.rounded_rectangle(
        (10*s, 30*s, 38*s, 39*s),
        radius=2*s,
        fill=(20, 68, 78, 255),
    )

    # D-pad and two action buttons.
    draw.rounded_rectangle((15*s, 31*s, 18*s, 38*s), radius=s,
                           fill=(217, 245, 232, 255))
    draw.rounded_rectangle((13*s, 33*s, 20*s, 36*s), radius=s,
                           fill=(217, 245, 232, 255))
    draw.ellipse((29*s, 32*s, 33*s, 36*s), fill=(255, 203, 100, 255))
    draw.ellipse((34*s, 34*s, 37*s, 37*s), fill=(105, 223, 177, 255))
    draw.line((12*s, 40*s, 36*s, 40*s), fill=(129, 224, 194, 255), width=s)

    image = image.resize((size, size), Image.Resampling.LANCZOS)
    image.save(ASSETS / "icon.png")


if __name__ == "__main__":
    ASSETS.mkdir(parents=True, exist_ok=True)
    make_icon()
