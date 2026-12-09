"""Bake six fish cutouts to a cropped, multi-view, per-species palette atlas.

Side views wrap the flank texture around a curved body. Axial views use six
separate RGBA references with phase-dependent fin and tail motion. Requires
Pillow and NumPy to build. The device reads SHL4 directly.
"""

import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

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
    uses_legacy_landmarks = any(name == source.stem for name, _ in SPECIES)
    refs = {}
    for row in range(2):
        for col in range(3):
            cell = sheet.crop(
                (col * cell_w, row * cell_h, (col + 1) * cell_w, (row + 1) * cell_h)
            )
            box = cell.getchannel("A").point(lambda a: 255 if a > 10 else 0).getbbox()
            if box is None:
                continue
            cell = cell.crop(box)
            if uses_legacy_landmarks:
                # These six sheets share the original mouth landmarks.
                w = round(side_width * width_fractions[col])
                h = round(side_height * (0.78, 0.83, 0.92)[col])
            else:
                h = round(side_height * (0.88, 0.92, 0.96)[col])
                w = max(1, round(h * cell.width / cell.height))
                if w > round(0.9 * side_width):
                    w = round(0.9 * side_width)
                    h = max(1, round(w * cell.height / cell.width))
            # Prefilter before the subpixel warp. Premultiplication protects transparent fins.
            tex = np.array(
                cell.convert("RGBa").resize((w * 3, h * 3), Image.Resampling.LANCZOS)
            )
            index = col if row else ANGLES - 1 - col
            refs[index] = (tex, w, h, col, row == 1)
    return refs


def axial_pose(tex, width, height, col, rear, phase, tile):
    # Coordinates cover the full reference silhouette, including its fins.
    tw, th = tile
    yy, xx = np.mgrid[0 : th * 2, 0 : tw * 2]
    u = ((xx + 0.5) / 2 - tw / 2) / width + 0.5
    v = ((yy + 0.5) / 2 - th / 2) / height + 0.5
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
        "RGBa", (tw * 2, th * 2), rgba.round().astype(np.uint8).tobytes()
    )
    out = img.resize(tile, Image.Resampling.LANCZOS).convert("RGBA")
    # Apply subtle matching overhead 3D ovoid volume shading to axial turning views so
    # lighting direction stays 100% consistent when a fish turns from side to front/rear!
    arr = np.asarray(out, dtype=np.float32)
    a_mask = arr[:, :, 3]
    vis = a_mask > 16
    if np.any(vis):
        ys, xs = np.nonzero(vis)
        y0, y1 = float(ys.min()), float(ys.max())
        x0, x1 = float(xs.min()), float(xs.max())
        cy = 0.5 * (y0 + y1)
        cx = 0.5 * (x0 + x1)
        ry = max(6.0, 0.5 * (y1 - y0))
        rx = max(4.0, 0.5 * (x1 - x0))
        yy_o, xx_o = np.mgrid[0:th, 0:tw]
        ny = np.clip((yy_o - cy) / ry, -1.0, 1.0)
        nx = np.clip((xx_o - cx) / rx, -1.0, 1.0)
        nz = np.sqrt(np.maximum(0.05, 1.0 - np.minimum(0.95, 0.72 * nx * nx + 0.72 * ny * ny)))
        # Match flank_pose overhead-front key light + crisp dorsal Fresnel rim + gentle sand bounce
        diffuse = np.clip(-ny * 0.68 + nz * 0.73, 0.0, 1.0)
        rim = ((1.0 - nz) ** 2.0) * np.clip(-ny + 0.18, 0.0, 1.0)
        bounce = np.clip(ny, 0.0, 1.0) * 0.08
        body_w = np.clip((a_mask - 95.0) / 150.0, 0.0, 1.0)
        fin_w = (1.0 - body_w) * np.clip(a_mask / 140.0, 0.0, 1.0)
        shade = 1.0 + body_w * (0.28 * diffuse - 0.16 + bounce) + fin_w * 0.07
        arr[:, :, :3] = np.clip(arr[:, :, :3] * shade[:, :, None] + (12.0 * rim * body_w)[:, :, None], 0, 255)
    return Image.fromarray(arr.round().astype(np.uint8), "RGBA")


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


def fish_sections(tex, girth, width, height):
    """Fit a cross-section to each body column; thin fins stay close to their plane."""
    alpha = tex[:, :, 3].astype(np.float32) / 255
    mass = np.cumsum(alpha ** 3, axis=0)
    # Ignore narrow fin extensions when estimating the solid trunk.
    top = np.argmax(mass >= 0.15 * mass[-1], axis=0) / 2
    bottom = np.argmax(mass >= 0.85 * mass[-1], axis=0) / 2
    radius = np.maximum(2, (bottom - top) * 0.72)
    middle = (top + bottom) / 2
    # Smooth individual fin rays out of the longitudinal profile.
    kernel = np.ones(13) / 13
    middle = np.convolve(np.pad(middle, 6, mode="edge"), kernel, mode="valid")
    radius = np.convolve(np.pad(radius, 6, mode="edge"), kernel, mode="valid")
    u = np.linspace(0, 1, tex.shape[1])
    trunk = np.sin(np.pi * np.clip((u - 0.16) / 0.84, 0, 1)) ** 0.65
    curve = girth * trunk * np.minimum(1, radius / max(1, 0.16 * height))
    v = ((np.arange(tex.shape[0])[:, None] + 0.5) / 2 - middle) / radius
    thickness = curve * np.sqrt(np.maximum(0, 1 - v * v))
    return u, (u - 0.5) * width, thickness


def flank_pose(tex, sections, tile, wave_amp, yaw, phase):
    u, x, thickness = sections
    tw, th = tile
    wave = wave_amp * (1 - u) ** 1.75 * np.sin(phase - 4.4 * u)
    gx = (np.arange(tw * 2) + 0.5) / 2 - tw / 2
    cs, sn = np.cos(yaw), np.sin(yaw)
    canvas = np.zeros((th * 2, tw * 2, 4), dtype=np.uint8)
    row_offset = th - tex.shape[0] // 2
    zbuf = np.full((tex.shape[0], tw * 2), -np.inf)
    for side in (-1, 1):
        z = wave + side * thickness
        px = x * cs - z * sn
        depth = x * sn + z * cs
        # Orient a normal from both slopes so gill covers & flanks turn sculpturally through overhead light.
        sy, sx = np.gradient(z, 0.5, x, axis=(0, 1))
        norm = np.sqrt(1 + sx * sx + sy * sy)
        nx, ny, nz = -side * sx / norm, -side * sy / norm, side / norm
        lx, lz = nx * cs - nz * sn, nx * sn + nz * cs
        diffuse = np.clip(lx * 0.16 - ny * 0.74 + lz * 0.66, 0, 1)
        sheen = np.clip(lx * 0.08 - ny * 0.48 + lz * 0.87, 0, 1) ** 5
        # Sculptural overhead dorsal Fresnel rim + warm sand-bounce belly fill + translucent fin glow!
        rim = ((1.0 - np.abs(lz)) ** 2.2) * np.clip(-ny + 0.15, 0, 1)
        bounce = np.clip(ny, 0, 1) * 0.09
        body = np.clip(thickness / 2.8, 0, 1) * np.clip((tex[:, :, 3] - 95) / 150, 0, 1)
        fin_glow = (1.0 - body) * np.clip(tex[:, :, 3] / 160, 0, 1)
        shade = 1 + body * (0.44 * diffuse - 0.27 + bounce) + fin_glow * 0.09
        spec_add = (10 * sheen + 15 * rim) * body
        rgb = np.clip(tex[:, :, :3] * shade[:, :, None] + spec_add[:, :, None], 0, 255)
        # Interpolate coverage and premultiplied color together at thin fin edges.
        colors = np.dstack([rgb * (tex[:, :, 3:] / 255), tex[:, :, 3]])
        for row, projected in enumerate(px):
            extrema = np.flatnonzero(np.diff(np.sign(np.diff(projected)))) + 1
            for part in np.split(np.arange(len(x)), extrema):
                if len(part) < 2:
                    continue
                if projected[part[0]] > projected[part[-1]]:
                    part = part[::-1]
                left, right = np.searchsorted(gx, projected[part[[0, -1]]])
                if left == right:
                    continue
                source = np.interp(gx[left:right], projected[part], part)
                first = source.astype(int)
                last = np.minimum(first + 1, len(x) - 1)
                t = (source - first)[:, None]
                sampled = colors[row, first] * (1 - t) + colors[row, last] * t
                zz = depth[row, first] * (1 - t[:, 0]) + depth[row, last] * t[:, 0]
                zrow = zbuf[row, left:right]
                visible = (sampled[:, 3] > 10) & (zz >= zrow)
                canvas[row_offset + row, left:right][visible] = sampled[visible].round().astype(np.uint8)
                zrow[visible] = zz[visible]
    im = Image.frombytes("RGBa", (tw * 2, th * 2), canvas.tobytes())
    return im.resize(tile, Image.Resampling.LANCZOS).convert("RGBA")


def preserve_markings(im, yaw, body_width):
    """Recover small authored markings after minification without tracing the silhouette."""
    pix = np.asarray(im)
    gray = im.convert("L")
    lum = np.asarray(gray, dtype=np.float32)
    blurred = np.asarray(gray.filter(ImageFilter.GaussianBlur(0.85)), dtype=np.float32)
    broad = np.asarray(gray.filter(ImageFilter.GaussianBlur(2.2)), dtype=np.float32)
    inner = np.asarray(im.getchannel("A").filter(ImageFilter.MinFilter(3)), dtype=np.float32)
    # Preserve the painted eye and gill contrasts where the head projects.
    face_x = im.width / 2 + 0.35 * body_width * np.cos(yaw)
    head = np.exp(-0.5 * ((np.arange(im.width) - face_x) / (0.13 * body_width)) ** 2)
    head *= 1 - max(0, -np.sin(yaw)) ** 2
    fine = np.clip(lum - blurred, -25, 25)
    local = np.clip(blurred - broad, -35, 35)
    detail = (0.65 * fine + head * (0.52 * fine + 0.55 * local)) * inner / 255
    out = pix.copy()
    out[:, :, :3] = np.clip(pix[:, :, :3] + detail[:, :, None], 0, 255).round().astype(np.uint8)
    return Image.fromarray(out)


def fish_views(source, tile, width, height, girth, wave_amp):
    """Bake the same body, fin coverage and palette for both atlas formats."""
    raw = Image.open(source).convert("RGBA")
    raw = raw.crop(raw.getchannel("A").point(lambda a: 255 if a > 12 else 0).getbbox())
    tex = np.asarray(raw.resize((width * 4, height * 2), Image.Resampling.LANCZOS), dtype=np.float32)
    sections = fish_sections(tex, girth, width, height)
    sheet = source.parent / "fish-views" / source.name
    refs = turn_references(source, width, height) if sheet.is_file() else {}
    # A tiny oblique angle keeps the mouth and tailstock separated in projected views.
    max_yaw = np.pi / 2 if refs else np.deg2rad(85)
    yaws = np.linspace(-max_yaw, max_yaw, ANGLES)
    poses = []
    for i, yaw in enumerate(yaws):
        for phase in np.arange(PHASES) * 2 * np.pi / PHASES:
            if i in refs:
                im = axial_pose(*refs[i], phase, tile)
            else:
                im = flank_pose(tex, sections, tile, wave_amp, yaw, phase)
            poses.append(preserve_markings(im, yaw, width))

    # Include both ends of the turn: the face and the flank share a single device palette.
    samples = []
    for im in poses[::PHASES // 2]:
        rgba = np.asarray(im)
        samples.append(rgba[rgba[:, :, 3] > 60, :3])
    samples = np.concatenate(samples)
    samples = samples[::max(1, len(samples) // 48000)]
    palette = Image.fromarray(samples.reshape(-1, 1, 3)).quantize(256)
    colors = np.asarray(palette.getpalette(), dtype=np.uint16).reshape(-1, 3)
    levels = (colors * (31, 63, 31) + 127) // 255
    lut = (levels[:, 0] << 11) | (levels[:, 1] << 5) | levels[:, 2]
    palette.putpalette(((levels * 255 + (15, 31, 15)) // (31, 63, 31)).astype(np.uint8).tobytes())
    return np.pad(lut, (0, 256 - len(lut))).astype("<u2").tobytes(), [encode_pose(im, palette) for im in poses], yaws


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
        source = ROOT / (species + ".png")
        raw = Image.open(source).getchannel("A").getbbox()
        ratio = (raw[2] - raw[0]) / (raw[3] - raw[1])
        width = min(109, round(55 * ratio))
        height = round(width / ratio)
        palette, poses, _ = fish_views(source, (W, H), width, height, girth, 8.2)
        tables.append(palette)
        frames.extend(poses)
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
