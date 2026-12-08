#!/usr/bin/env python3
"""Compile unified ESP-Shoal v3 3D-Glass-Aquarium SD-card & Studio packs (SHP2 / SHH2 / SHLY / SHL5).

Outputs into assets/v2/ (ready to copy directly to /sdcard/shoal/ on P4/S31 or run in Studio):
  pack.bin, pack.json
  habitats/<id>/{plate.rgb565, mid.lay, fore.lay, mask.bin, habitat.bin}
  species/<id>.sh5  (all 18 freshwater & marine species!)
"""

from pathlib import Path
import argparse
import json
import struct
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from pack_habitat import pack as pack_rgb565, planted_tank, foreground, RIVER_ROCKS, BLACKWATER_LEAVES
from pack_fish import turn_references, axial_pose, encode_pose, motion_row

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "assets"
DIORAMA = ASSETS / "diorama"
OUT = ASSETS / "v2"
W_PLATE, H_PLATE = 1024, 600
W_WIDE = 1120
ANGLES, PHASES = 11, 8

# Behavioral flag bits matching components/shoal_core/include/shoal.h
SP_BOTTOM = 1 << 0
SP_SCHOOLING = 1 << 1
SP_MARINE = 1 << 2
SP_SURFACE_BREATHER = 1 << 3
SP_GLASS_GRAZER = 1 << 4
SP_ANEMONE_HOST = 1 << 5
SP_CENTERPIECE = 1 << 6
SP_CAN_BREED = 1 << 7

# (id, label, png_name, tw, th, girth, flags, layer, food_mask, cruise, scale, flex, lips_or_none)
SPECIES_CATALOG = [
    ("neon-tetra",    "NEON",    "neon-tetra.png",    120, 64,  7.8, SP_SCHOOLING | SP_CAN_BREED,             2, 0x0B, 1.00, 0.78, 1.00,
     [(102, 37), (109, 37), (112, 36), (109, 36), (101, 36), (88, 35), (64, 36), (60, 37)]),
    ("bronze-cory",   "BRONZE",  "bronze-cory.png",   120, 64, 10.3, SP_BOTTOM | SP_SURFACE_BREATHER,         4, 0x0D, 1.00, 1.10, 0.85,
     [(97, 40), (102, 40), (105, 40), (103, 40), (97, 40), (83, 43), (64, 43), (60, 43)]),
    ("cherry-barb",   "CHERRY",  "cherry-barb.png",   120, 64,  8.0, SP_SCHOOLING,                            2, 0x0B, 1.12, 0.80, 1.05,
     [(100, 35), (109, 35), (112, 35), (110, 35), (100, 35), (88, 37), (64, 36), (60, 37)]),
    ("harlequin",     "RASBORA", "harlequin.png",     120, 64,  8.7, SP_SCHOOLING,                            1, 0x0B, 1.00, 0.82, 1.00,
     [(100, 34), (107, 34), (110, 34), (107, 34), (100, 34), (81, 37), (63, 36), (60, 36)]),
    ("honey-gourami", "HONEY",   "honey-gourami.png", 120, 64, 10.1, SP_SURFACE_BREATHER | SP_CENTERPIECE,    1, 0x0B, 0.63, 1.14, 0.90,
     [(91, 21), (100, 21), (102, 21), (100, 21), (92, 21), (82, 27), (66, 28), (60, 29)]),
    ("panda-cory",    "PANDA",   "panda-cory.png",    120, 64, 10.3, SP_BOTTOM | SP_SURFACE_BREATHER,         4, 0x0D, 1.00, 1.08, 0.85,
     [(99, 43), (106, 43), (108, 43), (105, 43), (98, 43), (83, 44), (63, 43), (60, 44)]),
    # New high-beauty Freshwater Showcase species
    ("discus",        "DISCUS",  "discus.png",        144, 108, 7.5, SP_CENTERPIECE | SP_CAN_BREED,           2, 0x0B, 0.56, 1.24, 0.65, None),
    ("angelfish",     "ANGEL",   "angelfish.png",     144, 116, 6.2, SP_CENTERPIECE,                          1, 0x0B, 0.60, 1.26, 0.72, None),
    ("betta",         "BETTA",   "betta.png",         148, 100, 8.2, SP_SURFACE_BREATHER | SP_CENTERPIECE,    0, 0x0B, 0.54, 1.18, 1.28, None),
    ("pleco",         "PLECO",   "pleco.png",         144, 78, 12.0, SP_BOTTOM | SP_GLASS_GRAZER,             4, 0x05, 0.72, 1.16, 0.70, None),
    # New Coral Reef Marine species
    ("clownfish",     "CLOWN",   "clownfish.png",     128, 72, 10.2, SP_MARINE | SP_ANEMONE_HOST | SP_CAN_BREED, 3, 0x0F, 0.84, 0.96, 1.18, None),
    ("blue-tang",     "BTANG",   "blue-tang.png",     144, 88,  9.2, SP_MARINE | SP_SCHOOLING | SP_CENTERPIECE,  1, 0x0F, 1.08, 1.18, 0.92, None),
    ("yellow-tang",   "YTANG",   "yellow-tang.png",   144, 92,  8.6, SP_MARINE | SP_SCHOOLING | SP_CENTERPIECE,  2, 0x0F, 1.02, 1.14, 0.90, None),
    ("anthias",       "ANTHIAS", "anthias.png",       128, 72,  8.4, SP_MARINE | SP_SCHOOLING,                1, 0x0B, 1.14, 0.88, 1.08, None),
    # v3 Showcase & Reef biodiversity expansion (18 species total!)
    ("electric-ram",  "RAM",     "electric-ram.png",  136, 86,  9.2, SP_CENTERPIECE | SP_CAN_BREED,           3, 0x0F, 0.78, 0.98, 0.96, None),
    ("koi",           "KOI",     "koi.png",           152, 78, 11.4, SP_CENTERPIECE | SP_SURFACE_BREATHER,    1, 0x0F, 0.72, 1.24, 1.10, None),
    ("moorish-idol",  "IDOL",    "moorish-idol.png",  148, 112, 6.4, SP_MARINE | SP_CENTERPIECE,              1, 0x0F, 0.68, 1.22, 0.78, None),
    ("mandarin",      "MANDARIN","mandarin.png",      128, 76,  9.6, SP_MARINE | SP_BOTTOM,                   4, 0x0D, 0.56, 0.92, 1.05, None),
]

STOCKS_CATALOG = [
    ("MIXED",    [0, 3, 2, 0, 5, 4, 3, 2],      8, 1, 0),
    ("EXOTIC",   [6, 7, 14, 0, 0, 8, 3, 5],     8, 9, 0),
    ("KOI",      [15, 15, 14, 0, 0, 2],         6, 9, 0),
    ("DISCUS",   [6, 6, 14, 0, 0, 5],           6, 9, 0),
    ("BETTA",    [8, 14, 3, 2, 0, 5],           6, 9, 0),
    ("NEON",     [0],                           1, 5, 0),
    ("CHERRY",   [2],                           1, 1, 0),
    ("RASBORA",  [3],                           1, 5, 0),
    ("HONEY",    [4, 3, 3],                     3, 1, 0),
    ("BRONZE",   [1, 3],                        2, 1, 0),
    ("PANDA",    [5, 0],                        2, 5, 0),
    ("REEF",     [10, 10, 16, 11, 12, 13, 13, 12], 8, 17, 1),
    ("CORAL+",   [16, 11, 12, 10, 10, 13, 13],  7, 17, 1),
    ("TANGS",    [11, 12, 16, 13, 10],          5, 17, 1),
]

HABITATS_CATALOG = [
    {
        "id": "wood", "label": "WOOD", "jpg": "habitat.jpg", "dir": "habitats/wood",
        "ambient": (228, 246, 214), "fog": (24, 78, 56), "fog_strength": 135,
        "caustic_power": 155, "sun_power": 148, "sun_dx": 12,
        "caustic_top": 460, "caustic_bot": 598, "current_vx": 10, "is_marine": 0,
        "diffuser": (92, 532),
        "substrate_y": [494, 502, 509, 515, 520, 514, 508, 503, 498],
        "default_stock": 1, "fauna_flags": 0x0F,
    },
    {
        "id": "river", "label": "RIVER", "jpg": "riverbank.jpg", "dir": "habitats/river",
        "ambient": (230, 248, 255), "fog": (68, 146, 168), "fog_strength": 155,
        "caustic_power": 215, "sun_power": 175, "sun_dx": 16,
        "caustic_top": 120, "caustic_bot": 598, "current_vx": 14, "is_marine": 0,
        "diffuser": (955, 485),
        "substrate_y": [503, 497, 492, 498, 505, 513, 521, 514, 507],
        "default_stock": 0, "fauna_flags": 0x1F,
    },
    {
        "id": "blackwater", "label": "AMBER", "jpg": "blackwater.jpg", "dir": "habitats/blackwater",
        "ambient": (244, 184, 114), "fog": (64, 42, 16), "fog_strength": 185,
        "caustic_power": 115, "sun_power": 138, "sun_dx": -6,
        "caustic_top": 385, "caustic_bot": 596, "current_vx": 6, "is_marine": 0,
        "diffuser": (128, 540),
        "substrate_y": [495, 505, 514, 510, 507, 513, 519, 510, 501],
        "default_stock": 2, "fauna_flags": 0x0F,
    },
    {
        "id": "reef", "label": "REEF", "jpg": "reef.jpg", "dir": "habitats/reef",
        "ambient": (212, 242, 255), "fog": (16, 98, 146), "fog_strength": 148,
        "caustic_power": 225, "sun_power": 190, "sun_dx": 10,
        "caustic_top": 260, "caustic_bot": 598, "current_vx": 12, "is_marine": 1,
        "diffuser": (920, 515),
        "substrate_y": [492, 504, 515, 522, 528, 520, 512, 500, 488],
        "default_stock": 11, "fauna_flags": 0xF0,
    },
]


def pack_rgb565_any(im: Image.Image) -> bytes:
    arr = np.asarray(im.convert("RGB"), dtype=np.uint16)
    rgb565 = ((arr[:, :, 0] >> 3) << 11) | ((arr[:, :, 1] >> 2) << 5) | (arr[:, :, 2] >> 3)
    return rgb565.astype("<u2").tobytes()


def pack_shly_layer(im: Image.Image, z_plane: int) -> bytes:
    """Compile an RGBA diorama plane into ultra-fast SHLY RLE format.

    Opaque runs store contiguous little-endian RGB565 for direct memcpy() into the scanline;
    soft anti-aliased edge runs store RGB565 + packed 4-bit alpha (1..14) for silky edges.
    """
    rgba = np.asarray(im.convert("RGBA"), dtype=np.uint8)
    h, w, _ = rgba.shape
    r = rgba[:, :, 0].astype(np.uint16)
    g = rgba[:, :, 1].astype(np.uint16)
    b = rgba[:, :, 2].astype(np.uint16)
    rgb565 = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    # Quantize alpha to 0..15; anything >= 242 becomes pure opaque (15) to maximize memcpy runs
    a4 = np.rint(rgba[:, :, 3].astype(np.float32) * (15.0 / 255.0)).astype(np.uint8)
    a4[rgba[:, :, 3] >= 242] = 15
    a4[rgba[:, :, 3] < 12] = 0

    row_offsets = [0]
    stream = bytearray()
    opaque_px = 0
    semi_px = 0

    for y in range(h):
        row_a = a4[y]
        row_c = rgb565[y]
        x = 0
        while x < w:
            if row_a[x] == 0:
                x += 1
                continue
            if row_a[x] == 15:
                x0 = x
                while x < w and row_a[x] == 15:
                    x += 1
                cnt = x - x0
                opaque_px += cnt
                stream += struct.pack("<HH", x0, 0x8000 | cnt)
                stream += row_c[x0:x].astype("<u2").tobytes()
            else:
                x0 = x
                while x < w and 0 < row_a[x] < 15:
                    x += 1
                cnt = x - x0
                semi_px += cnt
                stream += struct.pack("<HH", x0, cnt)
                stream += row_c[x0:x].astype("<u2").tobytes()
                # Pack 4-bit alpha pairs: lo4 = even index, hi4 = odd index
                sub_a = row_a[x0:x]
                if cnt & 1:
                    sub_a = np.append(sub_a, np.uint8(0))
                packed = sub_a[0::2] | (sub_a[1::2] << 4)
                stream += packed.tobytes()
        row_offsets.append(len(stream))

    header = struct.pack("<4sHHhHI", b"SHLY", w, h, z_plane, 0, len(stream))
    offsets_bytes = struct.pack(f"<{len(row_offsets)}I", *row_offsets)
    total = opaque_px + semi_px
    op_pct = (100.0 * opaque_px / total) if total else 0.0
    print(f"    SHLY z={z_plane:+4d}: {(len(header)+len(offsets_bytes)+len(stream))/1024:6.1f} KiB "
          f"(cov={100.0*total/(w*h):4.1f}%, opaque_memcpy={op_pct:4.1f}%)")
    return header + offsets_bytes + bytes(stream)


def reef_occluder_and_depth(plate: Image.Image):
    """Build multi-layer soft-feathered depth occlusion for Coral Reef left & right reef bommies."""
    arr = np.asarray(plate, dtype=np.float32)
    h, w, _ = arr.shape
    r, g, b = arr[:, :, 0], arr[:, :, 1], arr[:, :, 2]

    # Left and right coral reef rock formations (leave open turquoise water & central sand canyon clear!)
    yy, xx = np.mgrid[0:h, 0:w]
    # Coral pixels have distinct chromatic warmth/purple/green OR dark textured reef rock vs bright cyan water/white sand
    is_water = (b > r * 1.18) & (g > r * 1.08) & (b > 90) & (yy < 400)
    is_white_sand = (r > 145) & (g > 155) & (b > 140) & (xx > 220) & (xx < 780) & (yy > 340)
    left_zone = (xx < 350) & (yy > 70)
    right_zone = (xx > 660) & (yy > 50)
    near_left = (xx < 275) & (yy > 340)
    near_right = (xx > 715) & (yy > 320)

    mid_reef = (left_zone | right_zone) & (~is_water) & (~is_white_sand)
    near_reef = (near_left | near_right) & (~is_water) & (~is_white_sand)

    # Smooth morphological cleanup & soft anti-aliased edge feathering
    mid_img = Image.fromarray((mid_reef * 255).astype(np.uint8), "L")
    mid_img = mid_img.filter(ImageFilter.MedianFilter(3))
    mid_soft = np.asarray(mid_img.filter(ImageFilter.GaussianBlur(1.4)), dtype=np.float32) / 255.0

    near_img = Image.fromarray((near_reef * 255).astype(np.uint8), "L")
    near_img = near_img.filter(ImageFilter.MedianFilter(3))
    near_soft = np.asarray(near_img.filter(ImageFilter.GaussianBlur(1.4)), dtype=np.float32) / 255.0

    depth = np.zeros((h, w), dtype=np.uint8)
    # Layer 7 (z ~ 0) for mid coral formations, Layer 12 (z ~ +88) for near foreground coral/anemones
    mid_a = np.rint(mid_soft * 15).astype(np.uint8)
    near_a = np.rint(near_soft * 15).astype(np.uint8)
    depth[mid_a > 0] = (7 << 4) | mid_a[mid_a > 0]
    depth[near_a > 0] = (12 << 4) | near_a[near_a > 0]

    mask_1bit = Image.fromarray(((mid_soft > 0.5) | (near_soft > 0.5)).astype(np.uint8) * 255, "L").convert("1")
    return mask_1bit, depth


def build_soft_depth_from_mask(mask_1bit: Image.Image, near_polygons=None):
    """Upgrade 1-bit foreground mask into a silky 4-bit anti-aliased multi-layer depth map."""
    base = np.asarray(mask_1bit.convert("L"), dtype=np.uint8)
    soft = np.asarray(Image.fromarray(base, "L").filter(ImageFilter.GaussianBlur(1.3)), dtype=np.float32) / 255.0
    a = np.rint(soft * 15).astype(np.uint8)
    depth = np.zeros(base.shape, dtype=np.uint8)
    # Default mid-foreground occluder sits at layer 7 (z = -2 -> hides fish with z < 4, matching legacy!)
    depth[a > 0] = (7 << 4) | a[a > 0]
    if near_polygons:
        near = Image.new("L", (W_PLATE, H_PLATE), 0)
        d = ImageDraw.Draw(near)
        for poly in near_polygons:
            d.polygon(poly, fill=255)
        ns = np.asarray(near.filter(ImageFilter.GaussianBlur(1.3)), dtype=np.float32) / 255.0
        na = np.rint(ns * 15).astype(np.uint8)
        depth[na > 0] = (12 << 4) | na[na > 0]
    return depth


def encode_pose_smooth(im: Image.Image, palette: Image.Image) -> bytes:
    """Encode fish pose with zero-halo Floyd-Steinberg dithering for silky smooth 3D scale luster!"""
    rgba = np.asarray(im.convert("RGBA"), dtype=np.uint8)
    alpha = rgba[:, :, 3]
    box = Image.fromarray((alpha > 12).astype(np.uint8)).getbbox()
    left, top, right, bottom = box
    sub = rgba[top:bottom, left:right].copy()
    sub_a = sub[:, :, 3]
    # Fill transparent pixels with mean body RGB before dithering so dark transparent pixels NEVER bleed onto fin edges!
    vis = sub_a > 64
    if np.any(vis):
        mean_rgb = sub[vis, :3].mean(axis=0).astype(np.uint8)
        sub[~(sub_a > 12), :3] = mean_rgb
    rgb_im = Image.fromarray(sub[:, :, :3], "RGB")
    indices = np.asarray(rgb_im.quantize(palette=palette, dither=Image.Dither.FLOYDSTEINBERG), dtype=np.uint8)
    opacity = (sub_a.astype(np.uint16) * 15 + 127) // 255
    a_flat = opacity.astype(np.uint8).ravel()
    if len(a_flat) % 2:
        a_flat = np.pad(a_flat, (0, 1))
    packed_alpha = a_flat[::2] | (a_flat[1::2] << 4)
    return bytes([left, top, right - left, bottom - top]) + indices.tobytes() + packed_alpha.tobytes()


def pack_shan_cinemagraph(video_path: Path, patch_boxes, n_frames=14, fps_hz=8):
    """Extract seamless looping real-video cinemagraph patches into compact SHAN binary format.

    Returns (frame0_rgb_pil, shan_bytes).
    """
    import subprocess, tempfile
    if not (2 <= n_frames <= 64 and 1 <= fps_hz <= 60 and 1 <= len(patch_boxes) <= 4):
        raise ValueError("SHAN requires 2–64 frames, 1–60 Hz, and 1–4 patches")
    for x, y, w, h in patch_boxes:
        if min(x, y) < 0 or min(w, h) < 1 or x+w > W_PLATE or y+h > H_PLATE:
            raise ValueError(f"SHAN patch outside the plate: {(x, y, w, h)}")
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        # Extract n_frames + 3 frames over the 5s loop so we can smoothly blend the loop tail into frame 0!
        extract_fps = (n_frames + 3) / 4.8
        subprocess.run(
            ["ffmpeg", "-y", "-i", str(video_path), "-vf",
             f"fps={extract_fps:.3f},scale={W_PLATE}:{H_PLATE}:flags=lanczos",
             "-frames:v", str(n_frames + 3), str(td_path / "f_%03d.png")],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        raw_files = sorted(td_path.glob("f_*.png"))
        raw_arrs = [np.asarray(Image.open(p).convert("RGB"), dtype=np.float32) for p in raw_files]
        if len(raw_arrs) < 2:
            raise ValueError(f"cinemagraph needs at least two decoded frames: {video_path}")
        n_frames = min(n_frames, len(raw_arrs))
        frames = [raw_arrs[i].copy() for i in range(n_frames)]
        # Smooth 3-frame temporal loop cross-fade back into frame 0 -> 100% invisible seamless loop!
        for k in range(1, 4):
            if n_frames - k > 2:
                w = k / 4.0  # k=3 -> 0.75 of frame, k=2 -> 0.50, k=1 -> 0.25 of last -> 1.0 of frame 0!
                frames[n_frames - k] = frames[n_frames - k] * w + frames[0] * (1.0 - w)

        base_f0 = np.clip(frames[0], 0, 255).astype(np.uint8)
        header_len = 16 + len(patch_boxes) * 20
        cur_off = header_len
        table = bytearray()
        payload = bytearray()

        for (px, py, pw, ph) in patch_boxes:
            # Wide 20px cosine feather along interior boundaries (0px at outer edges or shared y=0..88 seam!)
            fx = np.ones(pw, dtype=np.float32)
            fy = np.ones(ph, dtype=np.float32)
            fpx = min(20, pw // 4, ph // 4)
            ramp = 0.5 - 0.5 * np.cos(np.linspace(0.0, np.pi, fpx, dtype=np.float32))
            if px > 0: fx[:fpx] = np.minimum(fx[:fpx], ramp)
            if px + pw < W_PLATE: fx[-fpx:] = np.minimum(fx[-fpx:], ramp[::-1])
            if py > 0: fy[:fpx] = np.minimum(fy[:fpx], ramp)
            if py + ph < H_PLATE: fy[-fpx:] = np.minimum(fy[-fpx:], ramp[::-1])
            mask = (fy[:, None] * fx[None, :])[:, :, None]

            base_patch = frames[0][py:py + ph, px:px + pw]
            blended_patches = []
            for fr in frames:
                p_arr = fr[py:py + ph, px:px + pw] * mask + base_patch * (1.0 - mask)
                blended_patches.append(np.clip(p_arr, 0, 255).astype(np.uint8))

            # Build dedicated 256-color palette across ALL frames of this single patch!
            sample_stack = np.vstack([bp[::2, ::2].reshape(-1, 3) for bp in blended_patches])
            if len(sample_stack) > 65536:
                sample_stack = sample_stack[::max(1, len(sample_stack) // 65536)]
            pal_im = Image.fromarray(sample_stack.reshape(-1, 1, 3), "RGB").quantize(256)
            pal_rgb = np.array(pal_im.getpalette()).reshape(-1, 3).astype(np.uint16)
            pal_565 = ((pal_rgb[:, 0] >> 3) << 11) | ((pal_rgb[:, 1] >> 2) << 5) | (pal_rgb[:, 2] >> 3)
            pal_bytes = np.pad(pal_565, (0, 256 - len(pal_565))).astype("<u2").tobytes()

            pal_off = cur_off
            payload += pal_bytes
            cur_off += 512
            data_off = cur_off
            for bp in blended_patches:
                q = np.asarray(Image.fromarray(bp, "RGB").quantize(palette=pal_im, dither=Image.Dither.FLOYDSTEINBERG), dtype=np.uint8)
                payload += q.tobytes()
                cur_off += pw * ph
            table += struct.pack("<hhhhHHII", px, py, pw, ph, len(blended_patches), 0, pal_off, data_off)

        hdr = struct.pack("<4sBBHII", b"SHAN", len(patch_boxes), fps_hz, 0, cur_off, 0)
        return Image.fromarray(base_f0, "RGB"), bytes(hdr) + bytes(table) + bytes(payload)


def pack_habitat_bin(spec):
    out = bytearray(178)
    out[0:4] = b"SHH2"
    out[4:20] = spec["id"].encode("ascii")[:15].ljust(16, b"\0")
    out[20:32] = spec["label"].encode("ascii")[:11].ljust(12, b"\0")
    out[32:35] = bytes(spec["ambient"])
    out[35:38] = bytes(spec["fog"])
    out[38] = spec["fog_strength"]
    out[39] = spec["caustic_power"]
    out[40] = spec["sun_power"]
    struct.pack_into("<b", out, 41, spec["sun_dx"])
    struct.pack_into("<HH", out, 42, spec["caustic_top"], spec["caustic_bot"])
    struct.pack_into("<bB", out, 46, spec["current_vx"], spec["is_marine"])
    struct.pack_into("<hh", out, 48, spec["diffuser"][0], spec["diffuser"][1])
    for i, sy in enumerate(spec["substrate_y"]):
        struct.pack_into("<h", out, 52 + 2 * i, sy)
    out[70] = 0  # obstacle_count (uses core presets or DIY override)
    out[71] = 0  # plant_count
    out[72] = spec["default_stock"]
    out[73] = spec["fauna_flags"]
    return bytes(out)


def render_species_shl5(spec):
    sp_id, label, png_name, tw, th, girth, flags, layer, food_mask, cruise, scale, flex, explicit_lips = spec
    source = ASSETS / png_name
    raw = Image.open(source).convert("RGBA")
    raw = raw.crop(raw.getchannel("A").point(lambda p: 255 if p > 12 else 0).getbbox())

    # Fit cleanly inside (tw, th) leaving breathing room for caudal swing and jaw drop
    max_w = int(tw * 0.90)
    max_h = int(th * 0.88)
    ratio = raw.width / raw.height
    if max_w / max_h > ratio:
        height = max_h
        width = max(16, round(height * ratio))
    else:
        width = max_w
        height = max(16, round(width / ratio))

    tex = np.array(raw.resize((width * 4, height * 2), Image.Resampling.LANCZOS))
    visible = tex[:, :, 3] > 60
    raw_samples = tex[visible][:, :3].astype(np.float32)
    # Build palette from shaded + softly-lit tonal range so 3D shading NEVER posterizes into blocky bright spots!
    s_dark = np.clip(raw_samples * 0.86, 0, 255)
    s_lit = np.clip(raw_samples * 1.07 + 7.0, 0, 255)
    combined_samples = np.vstack([raw_samples, s_dark, s_lit]).astype(np.uint8)
    if len(combined_samples) > 48000:
        step = max(1, len(combined_samples) // 48000)
        combined_samples = combined_samples[::step]
    palette = Image.fromarray(combined_samples.reshape(-1, 1, 3)).quantize(256)
    rgb = np.array(palette.getpalette()).reshape(-1, 3).astype(np.uint16)
    lut = (rgb[:, 0] >> 3) << 11 | (rgb[:, 1] >> 2) << 5 | (rgb[:, 2] >> 3)
    pal_bytes = np.pad(lut, (0, 256 - len(lut))).astype("<u2").tobytes()

    # Check if this species has authored 6-view turning reference sheets in assets/fish-views/
    ref_sheet = ASSETS / "fish-views" / png_name
    refs = turn_references(source, width, height) if (ref_sheet.is_file() and tw == 120 and th == 64) else {}

    u = np.linspace(0, 1, tex.shape[1])
    x = (u - 0.5) * width
    # Smooth volumetric body thickness profile (slender peduncle, fuller torso)
    curve = girth * np.sin(np.pi * np.clip((u - 0.14) / 0.86, 0, 1)) ** 0.65
    gx = (np.arange(tw * 2) + 0.5) / 2 - tw / 2
    wave_amp = 7.4 * (width / 100.0) * flex

    frames = []
    # Clamp yaw to [-82°, +82°] when no axial sheet exists so pure front/rear still retain lush curved thickness
    yaws = np.linspace(-np.pi / 2, np.pi / 2, ANGLES) if refs else np.linspace(-1.38, 1.38, ANGLES)

    for index, yaw in enumerate(yaws):
        for phase in np.arange(PHASES) * 2 * np.pi / PHASES:
            if index in refs:
                raw_frame = encode_pose_smooth(axial_pose(*refs[index], phase), palette)
            else:
                canvas = np.zeros((th * 2, tw * 2, 4), dtype=np.uint8)
                # Graceful traveling body & fin undulation (stronger on flowing tail, calm on head)
                wave = wave_amp * (1 - u) ** 1.75 * np.sin(phase - u * 4.4)
                y_offset = th - height
                for row, rgba in enumerate(tex):
                    y_rel = (row - height) / 2.0
                    ny = float(np.clip(y_rel / max(height * 0.48, 8.0), -0.82, 0.82))
                    # Gentle vertical girth ellipse so tall fish (Discus/Angelfish/Idol) keep crisp sleek fins
                    half_h_norm = max(girth * 1.75, height * 0.34)
                    thick = curve * np.sqrt(max(0.0, 1.0 - ((y_rel - 1.5) / half_h_norm) ** 2))
                    zbuf = np.full(tw * 2, -np.inf)
                    dst = canvas[y_offset + row]
                    for side in (-1, 1):
                        z = wave + side * thick
                        dz_dx = np.gradient(z, x)
                        # Analytical 3D surface normal on curved body + flexing tail
                        inv_n = 1.0 / np.sqrt(dz_dx * dz_dx + ny * ny + 1.0)
                        nx = -dz_dx * side * inv_n
                        n_y = ny * inv_n
                        nz = side * inv_n
                        # Rotate normal by yaw into camera/underwater light space
                        wnx = nx * np.cos(yaw) - nz * np.sin(yaw)
                        wnz = nx * np.sin(yaw) + nz * np.cos(yaw)
                        # Broad, velvety soft underwater Lambertian + gentle broad satin sheen (zero blocky spec islands!)
                        ndotl = np.clip(wnx * 0.14 - n_y * 0.72 + wnz * 0.68, 0.0, 1.0)
                        shade = 0.86 + 0.19 * ndotl
                        ndoth = np.clip(wnx * 0.08 - n_y * 0.42 + wnz * 0.90, 0.0, 1.0)
                        spec = 7.5 * (ndoth ** 3.2)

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
                            idxs = np.interp(gx[begin:end], px[part], part)
                            near = np.rint(idxs).astype(int)
                            values = rgba[near].astype(np.float32)
                            zz = depth[near]
                            valid = (values[:, 3] > 10) & (zz >= zbuf[begin:end])
                            if np.any(valid):
                                idx_v = near[valid]
                                body_w = np.clip((values[valid, 3] - 120.0) / 135.0, 0.0, 1.0)[:, None]
                                sh = 1.0 + (shade[idx_v, None] - 1.0) * body_w
                                sp_add = spec[idx_v, None] * body_w
                                values[valid, :3] = np.clip(values[valid, :3] * sh + sp_add, 0, 255)
                                dst[begin:end][valid] = values[valid].astype(np.uint8)
                                zbuf[begin:end][valid] = zz[valid]
                im = Image.fromarray(canvas, "RGBA").resize((tw, th), Image.Resampling.LANCZOS)
                raw_frame = encode_pose_smooth(im, palette)
            frames.append(raw_frame[:4] + motion_row(raw_frame) + raw_frame[4:])

    # Compute lip landmarks for angles 3..10 if not explicitly supplied
    if explicit_lips is not None:
        lips = explicit_lips
    else:
        # Detect right-most opaque nose pixel in neutral side view (index=5, phase=0)
        side_frame = frames[5 * PHASES]
        fx, fy, fw, fh = side_frame[:4]
        lip_y = min(th - 6, max(6, fy + int(fh * (0.64 if (flags & SP_BOTTOM) else 0.50))))
        nose_offset = max(8, (fx + fw - 3) - tw // 2)
        lips = []
        for idx in range(3, ANGLES):
            y_ang = yaws[idx]
            lx = int(round(tw / 2 + nose_offset * np.cos(y_ang)))
            lips.append((max(4, min(tw - 4, lx)), lip_y))

    header = bytearray(68)
    header[0:4] = b"SHL5"
    struct.pack_into("<HHBBBBBBHHH", header, 4,
                     tw, th, ANGLES, PHASES, 9, flags, layer, food_mask,
                     round(cruise * 256), round(scale * 256), round(flex * 256))
    header[20:36] = sp_id.encode("ascii")[:15].ljust(16, b"\0")
    header[36:52] = label.encode("ascii")[:15].ljust(16, b"\0")
    for k, (lx, ly) in enumerate(lips):
        header[52 + 2 * k] = lx
        header[52 + 2 * k + 1] = ly

    data_start = 68 + 512 + (len(frames) + 1) * 4
    offsets = [data_start]
    for fr in frames:
        offsets.append(offsets[-1] + len(fr))
    blob = bytes(header) + pal_bytes + struct.pack(f"<{len(offsets)}I", *offsets) + b"".join(frames)
    return blob


def main():
    parser = argparse.ArgumentParser(description="Compile ESP-Shoal SD-card & Studio resource packs")
    parser.add_argument("--habitats-only", action="store_true",
                        help="Only repack habitats & index (reuse existing .sh5 species files)")
    parser.add_argument("--diorama", action="store_true",
                        help="Pack custom wide 3-layer SHLY dioramas from assets/diorama/ if present")
    media = parser.add_mutually_exclusive_group()
    media.add_argument("--still", action="store_true", help="Replace existing video habitats with their editable still JPEGs")
    media.add_argument("--cinemagraph-dir", type=Path, default=None,
                        help="Directory containing <id>_cinemagraph.mp4 seamless loops to pack into anim.shn")
    args = parser.parse_args()

    # UNIFIED FULL-WIDTH zero-split cinemagraph regions (ZERO center split, BOTH sides move in unison!):
    # 8 seamless keyframes @ 3 keyfps -> temporally cross-faded at silky 15 Hz in C (~1.3-1.6 MiB per scene)!
    CINEMAGRAPH_PATCHES = {
        "wood": [
            (0,   0,   1024, 72),  # FULL-WIDTH unbroken shimmering emerald water surface & upper sunbeams
            (0,   72,  256, 192),  # Left lush swaying Vallisneria & aquatic stems
            (200, 492, 460, 108),  # Full sunlit sandy riverbed dappled sunlight caustics
        ],
        "river": [
            (0,   0,   1024, 80),  # FULL-WIDTH unbroken crystal turquoise water surface & diagonal sunbeams
            (848, 104, 176, 200),  # Right gracefully swaying Vallisneria grass blades
            (460, 456, 440, 144),  # Full sunlit white sand & foreground pebble caustics
        ],
        "blackwater": [
            (0,   0,   1024, 84),  # FULL-WIDTH unbroken warm golden water surface & volumetric sunbeam canopy
            (808, 84,  216, 220),  # Right gently swaying vertical hanging roots
            (296, 360, 232, 136),  # Center curled Catappa leaf warm sunlit shimmer
        ],
        "reef": [
            (0,   0,   1024, 76),  # FULL-WIDTH unbroken sparkling turquoise ocean surface & sunbeams!
            (0,   164, 240, 184),  # LEFT waving purple sea fan & branching corals (in sync with right!)
            (748, 84,  256, 188),  # RIGHT waving purple sea fan & pink soft corals
            (312, 460, 400, 140),  # Full central sunlit white coral sand canyon caustics
        ],
    }

    videos = {}
    if args.cinemagraph_dir:
        for ident in CINEMAGRAPH_PATCHES:
            if args.diorama and all((DIORAMA / ident / name).is_file() for name in ("far.jpg", "mid.png", "fore.png")):
                continue
            filename = f"{'amber' if ident == 'blackwater' else ident}_cinemagraph.mp4"
            videos[ident] = args.cinemagraph_dir / filename
            if not videos[ident].is_file():
                parser.error(f"missing cinemagraph source: {videos[ident]}")

    (OUT / "species").mkdir(parents=True, exist_ok=True)
    (OUT / "habitats").mkdir(parents=True, exist_ok=True)

    manifest = {"version": 2, "habitats": [], "species": [], "stocks": []}
    total_bytes = 0

    # 1. Pack all 4 rich habitats (optional wide 3-layer SHLY diorama when --diorama is passed)
    for spec in HABITATS_CATALOG:
        hdir = OUT / spec["dir"]
        hdir.mkdir(parents=True, exist_ok=True)
        ddir = DIORAMA / spec["id"]
        if args.diorama and (ddir / "far.jpg").is_file() and (ddir / "mid.png").is_file() and (ddir / "fore.png").is_file():
            far = Image.open(ddir / "far.jpg").convert("RGB")
            mid = Image.open(ddir / "mid.png").convert("RGBA")
            fore = Image.open(ddir / "fore.png").convert("RGBA")
            assert far.size == (W_WIDE, H_PLATE), f"Expected {W_WIDE}x{H_PLATE} for {ddir}/far.jpg"
            assert mid.size == (W_WIDE, H_PLATE) and fore.size == (W_WIDE, H_PLATE)

            rgb565 = pack_rgb565_any(far)
            (hdir / "plate.rgb565").write_bytes(rgb565)
            print(f"Habitat {spec['id']:10s} ({spec['label']}) [3D Glass Aquarium {W_WIDE}x{H_PLATE}]:")
            mid_blob = pack_shly_layer(mid, z_plane=0)
            fore_blob = pack_shly_layer(fore, z_plane=105)
            (hdir / "mid.lay").write_bytes(mid_blob)
            (hdir / "fore.lay").write_bytes(fore_blob)

            # Remove obsolete 600KB flat depth.bin (replaced by zero-overhead RLE mid.lay + fore.lay!)
            for stale in ("depth.bin", "anim.shn"):
                (hdir / stale).unlink(missing_ok=True)

            # Compact 1-bit compatibility mask from center-cropped mid|fore alpha
            mid_a = np.asarray(mid.crop((48, 0, 48 + W_PLATE, H_PLATE)).getchannel("A"))
            fore_a = np.asarray(fore.crop((48, 0, 48 + W_PLATE, H_PLATE)).getchannel("A"))
            mask = Image.fromarray(((mid_a > 128) | (fore_a > 128)).astype(np.uint8) * 255, "L").convert("1")
            (hdir / "mask.bin").write_bytes(mask.tobytes())
            (hdir / "habitat.bin").write_bytes(pack_habitat_bin(spec))
            sz = len(rgb565) + len(mid_blob) + len(fore_blob) + len(mask.tobytes()) + 178
            total_bytes += sz
            manifest["habitats"].append({
                "id": spec["id"], "label": spec["label"], "dir": spec["dir"],
                "marine": bool(spec["is_marine"]), "diorama_3d": True,
            })
            print(f"    total={sz/1024:.0f} KiB")
            continue

        anim_bytes = b""
        vid_path = videos.get(spec["id"])
        if not vid_path and not args.still and (hdir / "anim.shn").is_file():
            # The stock video sources are distributed as SHAN plus their registered first-frame plate.
            files = {"plate.rgb565": W_PLATE*H_PLATE*2, "mask.bin": W_PLATE*H_PLATE//8,
                     "depth.bin": W_PLATE*H_PLATE}
            for filename, expected_size in files.items():
                piece = hdir / filename
                if not piece.is_file() or piece.stat().st_size != expected_size:
                    parser.error(f"missing or invalid video companion: {piece}")
            (hdir / "habitat.bin").write_bytes(pack_habitat_bin(spec))
            size = sum((hdir / f).stat().st_size for f in (*files, "anim.shn", "habitat.bin"))
            total_bytes += size
            manifest["habitats"].append({"id": spec["id"], "label": spec["label"], "dir": spec["dir"],
                                         "marine": bool(spec["is_marine"]), "diorama_3d": False,
                                         "cinemagraph": True})
            print(f"Habitat {spec['id']}: preserved video, plate and occlusion maps")
            continue
        if vid_path:
            plate, anim_bytes = pack_shan_cinemagraph(
                vid_path, CINEMAGRAPH_PATCHES[spec["id"]], n_frames=8, fps_hz=3
            )
            (hdir / "anim.shn").write_bytes(anim_bytes)
        else:
            plate = Image.open(ASSETS / spec["jpg"]).convert("RGB")
            old_anim = hdir / "anim.shn"
            if old_anim.exists():
                old_anim.unlink()
        assert plate.size == (W_PLATE, H_PLATE), f"Expected 1024x600 for {spec['jpg']}"
        rgb565 = pack_rgb565_any(plate)
        (hdir / "plate.rgb565").write_bytes(rgb565)

        if spec["id"] == "wood":
            mask = planted_tank(plate)
            for pt in [(438, 518), (1006, 454)]:
                mask.putpixel(pt, 0)
            depth = build_soft_depth_from_mask(mask)
        elif spec["id"] == "river":
            mask = foreground(RIVER_ROCKS)
            depth = build_soft_depth_from_mask(mask, near_polygons=RIVER_ROCKS[1:])
        elif spec["id"] == "blackwater":
            mask = foreground(BLACKWATER_LEAVES)
            mask.putpixel((773, 484), 0)
            depth = build_soft_depth_from_mask(mask, near_polygons=BLACKWATER_LEAVES[1:])
        else:
            mask, depth = reef_occluder_and_depth(plate)

        for stale in ("mid.lay", "fore.lay"):
            sp = hdir / stale
            if sp.exists():
                sp.unlink()
        (hdir / "mask.bin").write_bytes(mask.tobytes())
        (hdir / "depth.bin").write_bytes(depth.tobytes())
        (hdir / "habitat.bin").write_bytes(pack_habitat_bin(spec))
        sz = len(rgb565) + len(mask.tobytes()) + depth.nbytes + len(anim_bytes) + 178
        total_bytes += sz
        manifest["habitats"].append({
            "id": spec["id"], "label": spec["label"], "dir": spec["dir"],
            "marine": bool(spec["is_marine"]), "diorama_3d": False, "cinemagraph": bool(anim_bytes),
        })
        anim_str = f" + SHAN {len(anim_bytes)/1024:.0f} KiB" if anim_bytes else ""
        print(f"Habitat {spec['id']:10s} ({spec['label']}): {sz/1024:.0f} KiB{anim_str}")

    # 2. Pack all 18 species into individual self-contained SHL5 files!
    for spec in SPECIES_CATALOG:
        sp_id, label = spec[0], spec[1]
        rel = f"species/{sp_id}.sh5"
        out_path = OUT / rel
        if args.habitats_only and out_path.is_file():
            blob_len = out_path.stat().st_size
        else:
            blob = render_species_shl5(spec)
            out_path.write_bytes(blob)
            blob_len = len(blob)
            print(f"Species {sp_id:14s} ({spec[3]}x{spec[4]}): {blob_len/1024:.1f} KiB")
        total_bytes += blob_len
        manifest["species"].append({
            "id": sp_id, "name": label, "file": rel,
            "marine": bool(spec[6] & SP_MARINE), "bottom": bool(spec[6] & SP_BOTTOM),
            "bytes": blob_len,
        })

    # 3. Pack binary index SHP2 (pack.bin) + JSON manifest (pack.json)
    buf = bytearray()
    buf += struct.pack("<4sBBBB", b"SHP2", len(HABITATS_CATALOG), len(SPECIES_CATALOG), len(STOCKS_CATALOG), 0)
    for spec in HABITATS_CATALOG:
        buf += spec["id"].encode("ascii")[:15].ljust(16, b"\0")
        buf += spec["label"].encode("ascii")[:11].ljust(12, b"\0")
        buf += spec["dir"].encode("ascii")[:47].ljust(48, b"\0")
    for spec in SPECIES_CATALOG:
        buf += spec[0].encode("ascii")[:15].ljust(16, b"\0")
        buf += spec[1].encode("ascii")[:15].ljust(16, b"\0")
        buf += f"species/{spec[0]}.sh5".encode("ascii")[:63].ljust(64, b"\0")
    for name, members, mcount, bottom, marine in STOCKS_CATALOG:
        padded = (members + [0] * 8)[:8]
        buf += name.encode("ascii")[:11].ljust(12, b"\0")
        buf += bytes(padded)
        buf += bytes([mcount, bottom, marine])
        manifest["stocks"].append({
            "name": name, "members": members, "bottom": bottom, "marine": bool(marine)
        })

    (OUT / "pack.bin").write_bytes(buf)
    (OUT / "pack.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"\nPacked ESP-Shoal v3 3D-Glass-Aquarium SD pack: {len(HABITATS_CATALOG)} habitats, "
          f"{len(SPECIES_CATALOG)} species, {len(STOCKS_CATALOG)} stocks -> {total_bytes / (1024*1024):.2f} MiB in {OUT}")


if __name__ == "__main__":
    main()
