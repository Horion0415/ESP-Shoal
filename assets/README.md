# Aquarium assets (ESP-Shoal v2)

The original fish, habitat and wildlife artwork is provided under the repository’s Apache-2.0 license. The stock SD pack contains 4 habitats, 18 species and 14 stock presets.

## Unified v2 Pack Layout (`assets/v2/` → `/sdcard/shoal/`)

`tools/pack_shoal.py` compiles all editable artwork into a self-contained, zero-recompile pack readable by both **ESP-Shoal Studio** (`--assets-dir assets/v2`) and **ESP32-P4 / ESP32-S31** (`/sdcard/shoal/`):

- `pack.bin` (`SHP2` binary manifest) & `pack.json` (Studio UI metadata)
- `habitats/<id>/`:
  - `plate.rgb565` — `1024 × 600` Bayer-dithered little-endian RGB565 backdrop
  - `anim.shn` (SHAN) stores the synchronized animated patches for the stock plate.
  - `depth.bin` — `1024 × 600` soft multi-layer depth-alpha map (high 4 bits = depth layer `0..15`, low 4 bits = anti-aliased edge alpha `0..15`)
  - `mask.bin` — `1024 × 600` 1-bit compatibility occluder mask
  - `habitat.bin` (`SHH2`) — water optics (`ambient`, `fog`, `fog_strength`, `caustic_power`, `sun_dx`, `current_vx`, `is_marine`, diffuser position), 9-point substrate contour, and default stock
- `species/<id>.sh5` (`SHL5` self-contained single-species binary):
  - Per-species tile dimensions (up to `192 × 128`), 11 yaw views × 8 swim phases, 9 alpha-weighted midline centers, behavioral flags (`BOTTOM`, `SCHOOLING`, `MARINE`, `SURFACE_BREATHER`, `GLASS_GRAZER`, `ANEMONE_HOST`, `CENTERPIECE`, `CAN_BREED`), calibrated lip landmarks, and a 256-color RGB565 palette.
- Legacy v1 files (`habitat.rgb565`, `riverbank.rgb565`, `blackwater.rgb565`, `*-mask.bin`, `fish-atlas.bin`) remain supported for Flash-only fallback builds (`CONFIG_SHOAL_ASSETS_FLASH=y`) and regression tests.

## Rebuilding Packs

```sh
python -m pip install -r tools/requirements.txt
python tools/pack_fauna.py    # Freshwater & marine wildlife (turtle, shark, anemone, jellyfish, stingray, shrimp, snail, fern)
python tools/pack_shoal.py    # Full 4-habitat, 18-species v2 SD pack -> assets/v2/
```

Legacy packers (`pack_fish.py`, `pack_habitat.py`, `pack_life.py`, `pack_water.py`) remain available when rebuilding Flash-embedded fallback material.

The default rebuild keeps each stock SHAN loop together with its first-frame plate. To replace the loops, supply your own MP4 inputs with `--cinemagraph-dir PATH` and FFmpeg on PATH. Use `--still` for still backgrounds. Use `--diorama` for custom 1120 × 600 layered art in `assets/diorama/<id>/` (`far.jpg`, `mid.png`, `fore.png`). The shipped 1024 × 600 scenes use depth maps.
