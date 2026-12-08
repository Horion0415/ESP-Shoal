#!/usr/bin/env python3
"""Bake the editable RGBA cutouts into indexed RGB565 sprites with four-bit edges."""

import math
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets/fauna"
# Input, native bounding box, swim phases. Transparent margins allow limbs/tentacles to move.
MODELS = [
    ("java-fern", 63, 77, 4),
    ("bamboo-shrimp", 63, 30, 4),
    ("trumpet-snail", 41, 23, 4),
    ("musk-turtle", 103, 56, 6),
    ("musk-turtle-oblique", 89, 55, 6),
    ("musk-turtle-front", 65, 53, 6),
    ("bull-shark", 173, 68, 8),
    # Marine coral reef wildlife
    ("anemone", 92, 86, 6),
    ("jellyfish", 64, 108, 8),
    ("stingray", 156, 98, 8),
    ("sea-turtle", 134, 84, 6),
    ("crab", 54, 38, 6),
]


def smooth(x):
    x = np.clip(x, 0, 1)
    return x * x * (3 - 2 * x)


def profile(u, v, cx, cy, sx, sy):
    return np.exp(-(((u - cx) / sx) ** 2) - ((v - cy) / sy) ** 2)


def deform(image, name, width, height, phase):
    # Sample a premultiplied image at twice device resolution.
    premul = np.array(image.convert("RGBa"), dtype=float)
    yy, xx = np.mgrid[0 : 2 * height, 0 : 2 * width]
    u = (xx + 0.5) / (2 * width)
    v = (yy + 0.5) / (2 * height)
    du = np.zeros_like(u)
    dv = np.zeros_like(v)
    swing = math.sin(phase)
    recovery = math.cos(phase)
    if name == "bull-shark":
        tail = smooth((0.66 - u) / 0.62)
        du += tail * (0.048 * np.sin(phase + 1.8 * u) + 0.014 * recovery)
        dv += 0.042 * tail * np.sin(phase + 2.4 * u)
        fin = profile(u, v, 0.68, 0.83, 0.11, 0.16)
        du += 0.017 * fin * recovery
        dv += 0.021 * fin * swing
    elif name.startswith("musk-turtle"):
        front = name.endswith("front")
        oblique = name.endswith("oblique")
        joints = (
            [(0.18, 0.84, -1), (0.82, 0.85, 1), (0.13, 0.60, 1), (0.87, 0.59, -1)]
            if front
            else [
                (0.17, 0.78, -1),
                (0.74 if oblique else 0.65, 0.82, 1),
                (0.87, 0.66, -1),
                (0.34, 0.68, 1),
            ]
        )
        for cx, cy, sign in joints:
            foot = profile(u, v, cx, cy, 0.12, 0.19) * smooth((v - 0.48) / 0.23)
            du += sign * foot * (0.115 * swing + 0.024 * recovery)
            dv += sign * foot * (0.07 * recovery - 0.016 * swing)
        head = profile(u, v, 0.56 if front else 0.87, 0.43, 0.105, 0.18)
        dv += 0.012 * head * recovery
    elif name == "bamboo-shrimp":
        fan = smooth((u - 0.56) / 0.32)
        du += 0.046 * fan * swing
        dv += 0.068 * fan * np.sin(phase + 9 * v)
        du += 0.022 * smooth((v - 0.63) / 0.28) * np.sin(phase + 16 * u)
    elif name == "trumpet-snail":
        foot = smooth((v - 0.65) / 0.24)
        du += 0.043 * foot * np.sin(phase + 5 * u)
        dv += 0.072 * smooth((u - 0.72) / 0.24) * swing
    elif name == "anemone":
        # Lush bubble-tip tentacles sway organically in reef surge; base stays anchored.
        crown = smooth((0.86 - v) / 0.72)
        du += crown * (0.055 * np.sin(phase + 4.2 * u + 2.5 * v) + 0.025 * swing)
        dv += crown * (0.026 * np.cos(phase + 5.0 * u))
    elif name == "jellyfish":
        # Pulsing bell contraction (top 40%) + trailing undulating ribbon tentacles (bottom 60%)
        bell = smooth((0.44 - v) / 0.36)
        pulse = math.sin(phase)
        du += bell * (u - 0.5) * 0.14 * pulse
        dv += bell * (v - 0.22) * (-0.09 * pulse)
        tent = smooth((v - 0.34) / 0.55)
        du += tent * (0.068 * np.sin(phase - 6.5 * v + 2.2 * u))
        dv += tent * (0.022 * np.cos(phase - 4.0 * v))
    elif name == "stingray":
        # Graceful flying-wing sinusoidal undulation along disc margin + trailing tail wave
        wing = smooth((0.88 - u) / 0.65)
        dv += wing * (0.055 * np.sin(phase - 5.2 * u) * (0.4 + 0.6 * np.abs(v - 0.45)))
        tail = smooth((0.36 - u) / 0.34) * smooth((v - 0.48) / 0.35)
        du += tail * 0.036 * np.sin(phase + 3.0 * v)
        dv += tail * 0.042 * np.cos(phase + 2.6 * u)
    elif name == "sea-turtle":
        # Graceful underwater bird-like flapping of long front flippers + subtle head breath
        top_flip = profile(u, v, 0.50, 0.28, 0.16, 0.22)
        bot_flip = profile(u, v, 0.64, 0.78, 0.16, 0.20)
        du += top_flip * (0.075 * recovery) + bot_flip * (-0.065 * recovery)
        dv += top_flip * (0.115 * swing) + bot_flip * (-0.095 * swing)
        head = profile(u, v, 0.84, 0.45, 0.12, 0.16)
        dv += head * (0.018 * recovery)
    elif name == "crab":
        # Sideways walking leg cycle + animated raised red claws!
        legs = smooth((0.46 - u) / 0.38) * smooth((v - 0.38) / 0.40)
        du += legs * 0.048 * np.sin(phase + 10.0 * v)
        dv += legs * 0.042 * np.cos(phase + 10.0 * u)
        claws = smooth((u - 0.48) / 0.38) * smooth((v - 0.32) / 0.40)
        dv += claws * (0.052 * swing)
        du += claws * (0.025 * recovery)
    else:
        tip = (1 - v) ** 1.7
        du += tip * (0.059 * np.sin(phase + 2.8 * u) + 0.023 * np.cos(phase + 6 * u))
        dv += 0.013 * tip * np.sin(phase + 5 * u)

    u = (u - 0.5 - du) * 1.08 + 0.5
    v = (v - 0.5 - dv) * 1.10 + 0.5
    sy, sx = premul.shape[:2]
    ax, ay = u * (sx - 1), v * (sy - 1)
    ix, iy = np.floor(ax).astype(int), np.floor(ay).astype(int)
    fx, fy = (ax - ix)[..., None], (ay - iy)[..., None]
    ix, iy = np.clip(ix, 0, sx - 2), np.clip(iy, 0, sy - 2)
    rgba = (1 - fy) * ((1 - fx) * premul[iy, ix] + fx * premul[iy, ix + 1]) + fy * (
        (1 - fx) * premul[iy + 1, ix] + fx * premul[iy + 1, ix + 1]
    )
    rgba[(u < 0) | (u > 1) | (v < 0) | (v > 1)] = 0
    return (
        Image.fromarray(rgba.round().clip(0, 255).astype("uint8"), "RGBa")
        .resize((width, height), Image.Resampling.LANCZOS)
        .convert("RGBA")
    )


def array(f, ctype, name, values):
    print(f"static const {ctype} {name}[] = {{", file=f)
    for i in range(0, len(values), 20):
        print("    " + ",".join(str(int(a)) for a in values[i : i + 20]) + ",", file=f)
    print("};", file=f)


def swatch_for(source):
    a = np.asarray(source)
    colors = a[:, :, :3][a[:, :, 3] > 60]
    return Image.fromarray(
        colors[:: max(1, len(colors) // 40000)].reshape((-1, 1, 3))
    ).quantize(256)


def palette_for(f, swatch, name, model):
    rgb = np.array(swatch.getpalette(), dtype=float).reshape((-1, 3))
    gains = [[0.90, 0.97, 0.84], [0.86, 0.95, 0.99], [0.89, 0.68, 0.46]]
    fog = [[38, 88, 66], [92, 155, 171], [79, 58, 32]]
    for s in range(3):
        for far in range(2):
            if model == "jellyfish":
                air = 0.08 if far else 0.02
            elif model in ("bull-shark", "stingray"):
                air = 0.28 if far else 0.14
            else:
                air = 0.19 if far else 0.045
            color = (
                np.clip(rgb * gains[s] * (1 - air) + np.array(fog[s]) * air, 0, 255)
                .round()
                .astype("uint16")
            )
            packed = (
                ((color[:, 0] >> 3) << 11)
                | ((color[:, 1] >> 2) << 5)
                | (color[:, 2] >> 3)
            )
            array(f, "uint16_t", f"{name}_p{s}_{far}", packed)


def frame_data(f, frame, swatch, symbol):
    rgb = np.asarray(
        frame.convert("RGB").quantize(palette=swatch, dither=Image.Dither.NONE)
    )
    alpha = (np.asarray(frame.getchannel("A"), dtype="uint16") * 15 + 127) // 255
    data = []
    rows = [0]
    for y in range(frame.height):
        x = 0
        while x < frame.width:
            if not alpha[y, x]:
                x += 1
                continue
            start = x
            opaque = alpha[y, x] == 15
            while (
                x < frame.width
                and alpha[y, x]
                and (alpha[y, x] == 15) == opaque
                and x - start < 127
            ):
                x += 1
            n = x - start
            data.extend([start, n | (128 if opaque else 0)])
            data.extend(rgb[y, start:x])
            if not opaque:
                data.extend(
                    int(alpha[y, i]) | ((int(alpha[y, i + 1]) << 4) if i + 1 < x else 0)
                    for i in range(start, x, 2)
                )
        rows.append(len(data))
    assert len(data) < 65536
    array(f, "uint16_t", symbol + "_rows", rows)
    array(f, "uint8_t", symbol + "_pixels", data)
    return f"{{{frame.width},{frame.height},{symbol}_rows,{symbol}_pixels}}", len(
        data
    ) + len(rows) * 2


def main():
    total = 0
    models = []
    with (ASSETS / "sprites.inc").open("w") as f:
        print("/* Generated by tools/pack_fauna.py. */", file=f)
        for name, w, h, n in MODELS:
            source = Image.open(ASSETS / (name + ".png")).convert("RGBA")
            source.thumbnail((420, 420), Image.Resampling.LANCZOS)
            ident = name.replace("-", "_")
            swatch = swatch_for(source)
            palette_for(f, swatch, ident, name)
            total += 3 * 2 * 256 * 2
            frames = []
            for i in range(n):
                pose = deform(source, name, w, h, math.tau * i / n)
                entry, sz = frame_data(f, pose, swatch, f"{ident}_{i}")
                total += sz
                frames.append(entry)
            print(
                f"static const FaunaFrame {ident}_frames[] = {{"
                + ",".join(frames)
                + "};",
                file=f,
            )
            palettes = (
                "{"
                + ",".join(
                    "{" + ident + f"_p{s}_0," + ident + f"_p{s}_1" + "}"
                    for s in range(3)
                )
                + "}"
            )
            models.append("{" + ident + "_frames," + str(n) + "," + palettes + "}")
        print(
            "static const FaunaModel fauna_models[] = {" + ",".join(models) + "};",
            file=f,
        )
    print(f"Frame data, row tables and palettes: {total:,} bytes.")


if __name__ == "__main__":
    main()
