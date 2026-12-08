#!/usr/bin/env python3
"""Bake photographed leaf silhouettes and material-locked lighting masks.

Edit the midribs and material polygons below, then run python tools/pack_water.py.
Requires NumPy and Pillow. Coordinates refer to the 1024 x 600 RGB565 plates.
"""

from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
scenes = ("habitat", "riverbank", "blackwater")
# Each polyline follows the midrib or root. Points are (scan, centre, half-width).
# 'x' scans columns and bends vertically; 'y' scans rows and bends horizontally.
leaves = [
    [
        (
            "x",
            4.7,
            [
                (262, 211, 3),
                (273, 207.5, 3.0),
                (284, 207.2, 3),
                (294, 209, 2.5),
                (305, 213, 2),
                (315, 218.5, 1.8),
                (325, 225.5, 1.8),
                (336, 235.2, 1.2),
                (341, 241, 1),
            ],
        ),
        (
            "x",
            4.2,
            [
                (914, 480, 8),
                (928, 474, 10),
                (941, 468, 10),
                (953, 464.5, 9),
                (965, 461.8, 7.8),
                (978, 460, 5.4),
                (991, 461, 4),
                (1004, 463.3, 2.1),
                (1014, 465, 1.3),
            ],
        ),
        (
            "x",
            4.2,
            [
                (248, 257, 2.8),
                (258, 249, 3.4),
                (268, 244.3, 3.7),
                (279, 240, 3.8),
                (291, 237.2, 3),
                (304, 235.1, 3.2),
                (317, 236, 2.6),
                (330, 238.2, 1.8),
                (340, 242.6, 1.2),
            ],
        ),
    ],
    [
        (
            "x",
            5.0,
            [
                (979, 299, 2),
                (964, 279, 4.5),
                (948, 265, 4.7),
                (934, 257.5, 4.1),
                (917, 249.2, 3.9),
                (903, 244.2, 2.4),
                (890, 240.9, 1.7),
                (876, 239.2, 1.3),
                (866, 239.8, 1.1),
                (856, 242.1, 1),
                (844, 242.1, 0.7),
            ],
        ),
        (
            "x",
            3.8,
            [
                (978, 184, 4.8),
                (966, 168.8, 5.5),
                (952, 156.1, 4),
                (941, 149, 3.4),
                (929, 143.8, 3.2),
                (916, 140.1, 2.2),
                (904, 135.7, 1.9),
                (891, 132.8, 1.5),
                (877, 132.1, 1.25),
                (865, 133.5, 1.3),
                (851, 136.5, 0.9),
            ],
        ),
        (
            "x",
            2.6,
            [
                (978, 220, 2),
                (963, 207.7, 2.7),
                (948, 201, 2.5),
                (932, 197.3, 2.0),
                (917, 195.3, 1.5),
                (905, 195.8, 1.4),
                (896, 197.3, 0.9),
            ],
        ),
    ],
    [
        (
            "y",
            3.6,
            [
                (218, 538.2, 3.2),
                (208, 540.4, 2.7),
                (198, 542.2, 3.1),
                (188, 542.2, 3.1),
                (179, 541.9, 3.2),
                (169, 539.4, 2.4),
                (161, 536.4, 1.9),
                (153, 532, 1.5),
                (151, 530.9, 1),
            ],
        ),
        (
            "y",
            3.2,
            [
                (48, 853, 1.5),
                (61, 851, 2),
                (75, 847.4, 2),
                (87, 844.2, 1.6),
                (104, 844, 1.6),
                (122, 844, 1.5),
                (139, 842.8, 1.2),
                (152, 843, 1.2),
                (163, 843.8, 1),
            ],
        ),
        (
            "y",
            2.6,
            [
                (148, 885.6, 2),
                (160, 882.4, 1.9),
                (172, 878.5, 2.3),
                (186, 873.7, 2),
                (196, 869.6, 1.9),
                (203, 866.3, 1.5),
                (207, 861, 1.4),
            ],
        ),
    ],
]


def unpack(img):
    a = img.astype(np.uint16)
    return np.stack([(a >> 11) & 31, (a >> 5) & 63, a & 31], axis=-1).astype(float)


def pack(v):
    a = np.clip(np.rint(v), 0, [31, 63, 31]).astype(np.uint16)
    return (a[:, :, 0] << 11) | (a[:, :, 1] << 5) | a[:, :, 2]


def smoothed(t):
    return np.clip(t, 0, 1) ** 2 * (3 - 2 * np.clip(t, 0, 1))


def make_leaf(im, leaf, pose):
    axis, amplitude, points = leaf
    pts = np.array(points)
    qroot = pts[0, 0]
    qtip = pts[-1, 0]
    pts = pts[np.argsort(pts[:, 0])]
    # A tightly cropped view in scan/cross coordinates.
    a = im.transpose(1, 0, 2) if axis == "x" else im
    lo = int(pts[0, 0])
    hi = int(pts[-1, 0]) + 1
    low = int((pts[:, 1] - pts[:, 2]).min()) - 10
    high = int((pts[:, 1] + pts[:, 2]).max()) + 11
    tile = a[lo:hi, low:high].copy()
    original = tile.copy()
    for q in range(lo, hi):
        u = (q - qroot) / (qtip - qroot)
        center = float(np.interp(q, pts[:, 0], pts[:, 1])) - low
        rad = float(np.interp(q, pts[:, 0], pts[:, 2]))
        row = tile[q - lo]
        src = original[q - lo]
        cross = np.arange(len(row))
        frac = (cross - center) / (rad + 3)
        lf = src[np.clip(int(np.floor(center - rad - 2)), 0, len(row) - 1)]
        rt = src[np.clip(int(np.ceil(center + rad + 2)), 0, len(row) - 1)]
        clean = (
            lf[None, :] * np.clip(0.5 - 0.5 * frac, 0, 1)[:, None]
            + rt[None, :] * np.clip(0.5 + 0.5 * frac, 0, 1)[:, None]
        )
        # Feather the lateral contour. Muted-water pixels are rejected by their color.
        delta = src - clean
        cw = smoothed((rad + 1.1 - abs(cross - center)) / 1.45)
        if axis == "x":
            ref = src[round(center)] - clean[round(center)]
            coef = (delta @ ref) / (np.dot(ref, ref) + 1e-5)
            cw *= smoothed((coef - 0.03) / 0.55)
        weight = cw[:, None]
        delta = delta * weight
        shift = pose / 6 * amplitude * smoothed(u)
        pos = cross - shift
        ip = np.floor(pos).astype(int)
        fr = pos - ip
        new = (
            delta[np.maximum(0, np.minimum(len(row) - 1, ip))] * (1 - fr[:, None])
            + delta[np.maximum(0, np.minimum(len(row) - 1, ip + 1))] * fr[:, None]
        )
        row[:] = src - delta + new
    if axis == "x":
        return (lo, low), original.transpose(1, 0, 2), tile.transpose(1, 0, 2)
    return (low, lo), original, tile


# Soft material boundaries, luminance floor, ridge threshold and edge feather.
lights = [
    [
        (
            [
                (237, 541),
                (289, 502),
                (371, 501),
                (436, 495),
                (500, 515),
                (539, 539),
                (512, 571),
                (398, 578),
                (311, 570),
            ],
            92,
            4,
            13,
        ),
        (
            [
                (549, 538),
                (644, 529),
                (703, 518),
                (768, 536),
                (809, 554),
                (782, 576),
                (687, 583),
                (627, 570),
            ],
            93,
            5,
            12,
        ),
        (
            [
                (228, -15),
                (807, -11),
                (796, 16),
                (719, 33),
                (645, 44),
                (494, 36),
                (379, 52),
                (291, 27),
            ],
            82,
            3,
            14,
        ),
    ],
    [
        (
            [
                (34, 214),
                (80, 164),
                (125, 128),
                (179, 112),
                (226, 122),
                (266, 151),
                (251, 180),
                (191, 199),
                (134, 220),
                (84, 248),
            ],
            135,
            4,
            11,
        ),
        (
            [
                (530, 407),
                (617, 379),
                (727, 362),
                (813, 366),
                (915, 393),
                (887, 419),
                (810, 443),
                (754, 474),
                (650, 480),
                (570, 459),
            ],
            143,
            4,
            16,
        ),
        (
            [
                (65, -12),
                (982, -12),
                (966, 27),
                (841, 37),
                (712, 48),
                (584, 56),
                (445, 41),
                (307, 63),
                (162, 46),
                (87, 28),
            ],
            133,
            5,
            14,
        ),
    ],
    [
        (
            [
                (138, 470),
                (191, 446),
                (251, 420),
                (304, 414),
                (376, 430),
                (402, 460),
                (369, 483),
                (283, 504),
                (205, 493),
            ],
            58,
            4,
            13,
        ),
        (
            [
                (504, 425),
                (544, 410),
                (604, 415),
                (654, 392),
                (703, 405),
                (704, 430),
                (676, 454),
                (624, 474),
                (554, 471),
            ],
            52,
            3,
            13,
        ),
        (
            [
                (246, -13),
                (772, -12),
                (739, 18),
                (645, 25),
                (574, 49),
                (530, 66),
                (466, 58),
                (398, 46),
                (344, 63),
                (288, 33),
            ],
            52,
            2,
            17,
        ),
    ],
]


def runs(mask):
    idx = np.flatnonzero(np.diff(np.r_[False, mask, False].astype("int8")))
    return list(zip(idx[::2], idx[1::2]))


def array(f, ctype, name, data, width=16):
    print(f"static const {ctype} {name}[] = {{", file=f)
    for i in range(0, len(data), width):
        print("    " + ",".join(str(int(v)) for v in data[i : i + width]) + ",", file=f)
    print("};", file=f)


def leaf_data(f, source):
    all_info = []
    words = []
    for name, im, shapes in zip(scenes, source, leaves):
        for blade in shapes:
            poses = []
            for pose in range(-6, 7):
                (ox, oy), old, new = make_leaf(im, blade, pose)
                old, new = pack(old), pack(new)
                mask = old != new
                ys, xs = np.where(mask)
                if not xs.size:
                    poses.append((0, 0, 0, 0, 0))
                    continue
                x, y = xs.min(), ys.min()
                w, h = xs.max() - x + 1, ys.max() - y + 1
                start = len(words)
                for j in range(y, y + h):
                    rs = runs(mask[j])
                    if not rs:
                        continue
                    words.append(((j - y) << 8) | len(rs))
                    for l, r in rs:
                        words.append(((l - x) << 8) | (r - l))
                        words.extend(new[j, l:r].tolist())
                words.append(65535)
                poses.append((ox + x, oy + y, w, h, start))
            all_info.append(poses)
    array(f, "uint16_t", "leaf_pixels", words)
    print("static const LeafPose leaf_poses[SHOAL_SCENES][3][13] = {", file=f)
    for n in range(3):
        print("    {", file=f)
        for p in all_info[n * 3 : n * 3 + 3]:
            print(
                "        {"
                + ", ".join("{" + ",".join(map(str, row)) + "}" for row in p)
                + "},",
                file=f,
            )
        print("    },", file=f)
    print("};", file=f)
    return len(words) * 2


def light_weights(im, spec, patch, scene):
    polygon, floor, ridge, feather = spec
    limit = Image.new("L", (1024, 600))
    ImageDraw.Draw(limit).polygon(polygon, fill=255)
    envelope = (
        np.asarray(limit.filter(ImageFilter.GaussianBlur(feather))).astype(float) / 255
    )
    lum = (
        im[:, :, 0] * (0.2126 * 255 / 31)
        + im[:, :, 1] * (0.7152 * 255 / 63)
        + im[:, :, 2] * (0.0722 * 255 / 31)
    )
    chan = Image.fromarray(np.rint(lum).astype("uint8"))
    local = np.asarray(chan.filter(ImageFilter.GaussianBlur(0.95)), dtype=float)
    broad = np.asarray(chan.filter(ImageFilter.GaussianBlur(6)), dtype=float)
    crest = local - broad
    bright = smoothed((local - floor) / 47)
    # Clear water has sharp sunlight ridges. Tannin picks out existing soft rays.
    if scene == 2 and patch == 2:
        base = np.asarray(chan.filter(ImageFilter.GaussianBlur(14)), dtype=float)
        ridge_weight = 0.4 * smoothed((local - floor) / 36) + 0.6 * smoothed(
            (local - base + 3) / 17
        )
    else:
        ridge_weight = smoothed((crest - ridge) / 19)
    return np.rint(envelope * bright * ridge_weight * 15).astype(np.uint8)


def light_data(f, source):
    info = []
    total = 0
    for sc, im in enumerate(source):
        ls = []
        for k, spec in enumerate(lights[sc]):
            weight = light_weights(im, spec, k, sc)
            # Two-pixel sampling suppresses grain and keeps the map small.
            a = (
                weight[::2, ::2].astype("uint16")
                + weight[1::2, ::2]
                + weight[::2, 1::2]
                + weight[1::2, 1::2]
                + 2
            ) // 4
            ys, xs = np.where(a >= 2)
            x, y = xs.min(), ys.min()
            w, h = xs.max() - x + 1, ys.max() - y + 1
            a = a[y : y + h, x : x + w].copy()
            a[a < 2] = 0
            rows = [0]
            data = []
            name = f"glint_{sc}_{k}"
            for row in a:
                for l, r in runs(row != 0):
                    while l < r:
                        n = min(254, r - l)
                        data.extend((l & 255, l >> 8, n))
                        data.extend(
                            int(row[j]) | (int(row[j + 1]) << 4 if j + 1 < l + n else 0)
                            for j in range(l, l + n, 2)
                        )
                        l += n
                rows.append(len(data))
            assert len(data) < 65536
            array(f, "uint16_t", name + "_rows", rows)
            array(f, "uint8_t", name + "_map", data, 24)
            ls.append((x * 2, y * 2, w * 2, h * 2, name))
            total += len(data) + 2 * len(rows)
        info.append(ls)
    print("static const LightMap material_lights[SHOAL_SCENES][3] = {", file=f)
    for ls in info:
        print("    {", file=f)
        for x, y, w, h, n in ls:
            print(f"        {{{x},{y},{w},{h},{n}_rows,{n}_map}},", file=f)
        print("    },", file=f)
    print("};", file=f)
    return total


if __name__ == "__main__":
    inputs = [
        unpack(
            np.fromfile(ROOT / "assets" / (name + ".rgb565"), dtype="<u2").reshape(
                600, 1024
            )
        )
        for name in scenes
    ]
    with (ROOT / "components/shoal_core/shoal_water_data.inc").open("w") as out:
        print("/* Generated by tools/pack_water.py. */", file=out)
        leaf_bytes = leaf_data(out, inputs)
        light_bytes = light_data(out, inputs)
    print(f"Leaves {leaf_bytes:,} bytes; lighting {light_bytes:,} bytes.")
