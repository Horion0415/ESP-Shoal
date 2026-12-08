"""Bake six fish cutouts to a cropped, multi-view, per-species palette atlas.

Side views wrap the flank texture around a curved body. Axial views use six
separate RGBA references with phase-dependent fin and tail motion. Requires
Pillow and NumPy to build. The device reads SHL4 directly.
"""

import struct
from pathlib import Path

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


def turn_references(source, side_width, side_height):
    sheet = Image.open(source.parent / "fish-views" / source.name).convert("RGBA")
    cell_w, cell_h = sheet.width // 3, sheet.height // 2
    cory = source.stem in ("bronze-cory", "panda-cory")
    width_fractions = (0.42, 0.46, 0.61) if cory else (0.33, 0.39, 0.59)
    refs = {}
    for row in range(2):
        for col in range(3):
            cell = sheet.crop(
                (col * cell_w, row * cell_h, (col + 1) * cell_w, (row + 1) * cell_h)
            )
            alpha = np.asarray(cell.getchannel("A"))
            cell = cell.crop(Image.fromarray(alpha > 10).getbbox())
            w = round(side_width * width_fractions[col])
            h = round(side_height * (0.78, 0.83, 0.92)[col])
            # Prefilter before the subpixel warp. Premultiplication protects transparent fins.
            tex = np.array(
                cell.convert("RGBa").resize((w * 3, h * 3), Image.Resampling.LANCZOS)
            )
            index = col if row else ANGLES - 1 - col
            refs[index] = (tex, w, h, col, row == 1)
    return refs


def axial_pose(tex, width, height, col, rear, phase):
    # Coordinates cover the full reference silhouette, including its fins.
    yy, xx = np.mgrid[0 : H * 2, 0 : W * 2]
    u = ((xx + 0.5) / 2 - W / 2) / width + 0.5
    v = ((yy + 0.5) / 2 - H / 2) / height + 0.5
    center = (0.50, 0.52, 0.62)[col]
    distance = u - center
    wing = np.clip((abs(distance) - 0.20) / 0.24, 0, 1) ** 2
    wing *= np.exp(-(((v - 0.65) / 0.17) ** 2))
    stroke = np.sin(phase + np.sign(distance) * 0.32 + 1.7 * v)
    du = 0.055 * np.sign(distance) * wing * stroke
    dv = 0.047 * wing * np.cos(phase + 1.7 * v)
    if rear:
        # The nearest caudal fin bends across the departing tailstock.
        axis = (0.5, 0.39, 0.13)[col]
        caudal = np.exp(-(((u - axis) / (0.16 + 0.025 * col)) ** 2))
        span = np.minimum(1, 0.38 + abs(v - 0.45) * 1.45)
        du += 0.077 * caudal * span * np.sin(phase - 1.1 * v)
        dv += 0.023 * caudal * np.cos(phase + 0.8 * v)
    elif col:
        # In oblique front views the tail recedes on the left of the fish.
        caudal = np.clip((0.34 - u) / 0.26, 0, 1) ** 2
        du += 0.048 * caudal * np.sin(phase - 1.3 * v)
        dv += 0.042 * caudal * np.cos(phase - 0.8 * v)
    ix = (u - du) * tex.shape[1] - 0.5
    iy = (v - dv) * tex.shape[0] - 0.5
    x0 = np.floor(ix).astype(int)
    y0 = np.floor(iy).astype(int)
    fx, fy = ix - x0, iy - y0
    rgba = np.zeros((*ix.shape, 4), dtype=np.float32)
    for dx, dy, weight in (
        (0, 0, (1 - fx) * (1 - fy)),
        (1, 0, fx * (1 - fy)),
        (0, 1, (1 - fx) * fy),
        (1, 1, fx * fy),
    ):
        x, y = x0 + dx, y0 + dy
        valid = (x >= 0) & (y >= 0) & (x < tex.shape[1]) & (y < tex.shape[0])
        rgba[valid] += tex[y[valid], x[valid]] * weight[valid, None]
    img = Image.frombytes(
        "RGBa", (W * 2, H * 2), rgba.round().astype(np.uint8).tobytes()
    )
    return img.resize((W, H), Image.Resampling.LANCZOS).convert("RGBA")


def encode_pose(im, palette):
    alpha = np.asarray(im.getchannel("A"))
    box = Image.fromarray((alpha > 12).astype(np.uint8)).getbbox()
    left, top, right, bottom = box
    tile = im.crop(box)
    indices = np.asarray(
        tile.convert("RGB").quantize(palette=palette, dither=Image.Dither.NONE)
    )
    opacity = (np.asarray(tile.getchannel("A")).astype(np.uint16) * 15 + 127) // 255
    alpha = opacity.astype(np.uint8).ravel()
    if len(alpha) % 2:
        alpha = np.pad(alpha, (0, 1))
    packed_alpha = alpha[::2] | (alpha[1::2] << 4)
    return (
        bytes([left, top, right - left, bottom - top])
        + indices.tobytes()
        + packed_alpha.tobytes()
    )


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
    refs = turn_references(source, width, height)
    for index, yaw in enumerate(np.linspace(-np.pi / 2, np.pi / 2, ANGLES)):
        for phase in np.arange(PHASES) * 2 * np.pi / PHASES:
            if index in refs:
                yield encode_pose(axial_pose(*refs[index], phase), palette)
                continue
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
            yield encode_pose(im, palette)


def motion_row(frame):
    """Track the alpha-weighted midline of nine cross-sections of a turn."""
    _, top, w, h = frame[:4]
    count = w * h
    packed = np.frombuffer(frame, dtype=np.uint8, offset=4 + count)
    alpha = np.stack((packed & 15, packed >> 4), axis=1).ravel()[:count].reshape(h, w)
    # A small lateral neighborhood is stable across isolated fin rays and barbels.
    centers = []
    for u in np.linspace(0, w - 1, 9):
        weights = np.maximum(0, 1 - np.abs(np.arange(w) - u) / 4)
        profile = alpha @ weights
        ys = top + np.arange(h)
        mean = np.average(ys, weights=profile) if profile.sum() else top + h / 2
        centers.append(round(2 * mean))
    return bytes(centers)


if __name__ == "__main__":
    tables, frames = [], []
    for species, girth in SPECIES:
        rendered = views(ROOT / (species + ".png"), girth)
        tables.append(next(rendered))
        frames.extend(rendered)
    frames = [frame[:4] + motion_row(frame) + frame[4:] for frame in frames]
    header = struct.pack("<4sBBBBBB2x", b"SHL4", W, H, ANGLES, PHASES, len(SPECIES), 9)
    offset = len(header) + len(tables) * 512 + (len(frames) + 1) * 4
    offsets = [offset]
    for frame in frames:
        offsets.append(offsets[-1] + len(frame))
    blob = (
        header
        + b"".join(tables)
        + struct.pack(f"<{len(offsets)}I", *offsets)
        + b"".join(frames)
    )
    (ROOT / "fish-atlas.bin").write_bytes(blob)
    print(f"{len(SPECIES)} species, {len(frames)} poses, {len(blob):,} bytes")
