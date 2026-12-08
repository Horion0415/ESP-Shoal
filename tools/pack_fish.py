"""Bake six fish cutouts to a cropped, multi-view, per-species palette atlas.

Each scanline wraps the texture around both sides of a curved body. Inverse
sampling and a depth test avoid cracks during a head-on turn. Python: Pillow,
NumPy. The device consumes the generated file without either dependency.
"""

from pathlib import Path
import struct
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1] / "assets"
W, H, ANGLES, PHASES = 120, 64, 11, 8
SPECIES = [
    ("neon-tetra", 7.8),
    ("bronze-cory", 10.3),
    ("cherry-barb", 8.0),
    ("harlequin", 8.7),
    ("honey-gourami", 10.1),
    ("panda-cory", 10.3),
]


def views(source, girth):
    raw = Image.open(source).convert("RGBA")
    raw = raw.crop(raw.getchannel("A").getbbox())
    width = min(109, round(55 * raw.width / raw.height))
    height = round(width * raw.height / raw.width)
    tex = np.array(raw.resize((width * 4, height * 2), Image.Resampling.LANCZOS))
    visible = tex[:, :, 3] > 64
    samples = tex[visible][:, :3].reshape(-1, 1, 3)
    palette = Image.fromarray(samples).quantize(256)
    rgb = np.array(palette.getpalette()).reshape(-1, 3).astype(np.uint16)
    lut = (rgb[:, 0] >> 3) << 11 | (rgb[:, 1] >> 2) << 5 | (rgb[:, 2] >> 3)
    yield np.pad(lut, (0, 256 - len(lut))).astype("<u2").tobytes()
    u = np.linspace(0, 1, tex.shape[1])
    x = (u - 0.5) * width
    curve = girth * np.sin(np.pi * np.clip((u - 0.16) / 0.84, 0, 1)) ** 0.65
    gx = (np.arange(W * 2) + 0.5) / 2 - W / 2
    for yaw in np.linspace(-np.pi / 2, np.pi / 2, ANGLES):
        for phase in np.arange(PHASES) * 2 * np.pi / PHASES:
            canvas = np.zeros((H * 2, W * 2, 4), dtype=np.uint8)
            wave = 8.2 * (1 - u) ** 1.8 * np.sin(phase - u * 4.3)
            for row, rgba in enumerate(tex):
                y = (row - height) / 2
                # Smooth thickness (fin transparency must not fracture a scanline).
                thick = curve * np.sqrt(max(0, 1 - ((y - 2) / (girth * 1.65)) ** 2))
                zbuf = np.full(W * 2, -np.inf)
                dst = canvas[H - height + row]
                for side in (-1, 1):
                    z = wave + side * thick
                    px = x * np.cos(yaw) - z * np.sin(yaw)
                    depth = x * np.sin(yaw) + z * np.cos(yaw)
                    extrema = np.nonzero(np.diff(np.sign(np.diff(px))))[0] + 1
                    for part in np.split(np.arange(len(px)), extrema):
                        if len(part) < 2:
                            continue
                        if px[part[0]] > px[part[-1]]:
                            part = part[::-1]
                        begin, end = np.searchsorted(gx, [px[part[0]], px[part[-1]]])
                        if end <= begin:
                            continue
                        indices = np.interp(gx[begin:end], px[part], part)
                        near = np.rint(indices).astype(int)
                        values = rgba[near]
                        zz = depth[near]
                        valid = (values[:, 3] > 10) & (zz >= zbuf[begin:end])
                        dst[begin:end][valid] = values[valid]
                        zbuf[begin:end][valid] = zz[valid]
            im = Image.fromarray(canvas).resize((W, H), Image.Resampling.LANCZOS)
            alpha = np.asarray(im.getchannel("A"))
            box = Image.fromarray((alpha > 12).astype(np.uint8)).getbbox()
            left, top, right, bottom = box
            tile = im.crop(box)
            indices = np.asarray(
                tile.convert("RGB").quantize(palette=palette, dither=Image.Dither.NONE)
            )
            opacity = (
                np.asarray(tile.getchannel("A")).astype(np.uint16) * 15 + 127
            ) // 255
            alpha = opacity.astype(np.uint8).ravel()
            if len(alpha) % 2:
                alpha = np.pad(alpha, (0, 1))
            packed_alpha = alpha[::2] | (alpha[1::2] << 4)
            yield (
                bytes([left, top, right - left, bottom - top])
                + indices.tobytes()
                + packed_alpha.tobytes()
            )


if __name__ == "__main__":
    tables, frames = [], []
    for species, girth in SPECIES:
        rendered = views(ROOT / (species + ".png"), girth)
        tables.append(next(rendered))
        frames.extend(rendered)
    header = struct.pack("<4sBBBBB3x", b"SHL3", W, H, ANGLES, PHASES, len(SPECIES))
    offset = len(header) + len(tables) * 512 + (len(frames) + 1) * 4
    offsets = [offset]
    for frame in frames:
        offsets.append(offsets[-1] + len(frame))
    blob = (
        header
        + b"".join(tables)
        + struct.pack("<%dI" % len(offsets), *offsets)
        + b"".join(frames)
    )
    (ROOT / "fish-atlas.bin").write_bytes(blob)
    print(f"{len(SPECIES)} species, {len(frames)} poses, {len(blob):,} bytes")
