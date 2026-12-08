# Aquarium assets

The habitat images and animal cutouts are original AI-generated artwork for ESP-Shoal. The editable inputs and generated runtime files are included. To the extent the contributors hold rights in the artwork, they provide it under the repository's Apache-2.0 license.

| Input | Runtime format |
| --- | --- |
| `habitat.jpg`, `riverbank.jpg`, `blackwater.jpg` | 1024 × 600 little-endian RGB565, with dithering. Each foreground mask uses one bit per pixel, most significant bit first. |
| Six side views and [turning reference sheets](fish-views/README.md) | SHL3 atlas. Each species has a 256-color RGB565 palette, 11 views and 8 tail phases. Each cropped frame stores palette indices and four-bit alpha. |
| `life/*.png` | Small native sprites for shrimp, snails and rooted plants. |
| [`fauna/*.png`](fauna/README.md) | Palette and alpha spans for the turtle, shark, filter shrimp, trumpet snail and Java fern. |

To replace a fish, supply a transparent right-facing side view and its six matching turning references. Keep the species order in `tools/pack_fish.py` and `components/shoal_core/shoal_catalog.h` aligned. Update its viewer thumbnail and field guide entry. For a new background, trace the foreground geometry in `pack_habitat.py` so fish can swim behind it. Place the [snail paths and plant roots](../components/shoal_core/shoal_life.c) on the new plate.

For moving foliage, trace each leaf midrib or hanging root from anchor to tip in [pack_water.py](../tools/pack_water.py). Each point gives a scan coordinate, a centre and a half-width in native pixels. Adjust the lighting polygons to follow sunlit rock, substrate or surface reflections. Run the water packer after rebuilding the habitat plates.

From the repository root, inside a Python virtual environment:

```sh
python -m pip install pillow numpy
python tools/pack_fish.py
python assets/pack_habitat.py
python tools/pack_life.py
python tools/pack_fauna.py
python tools/pack_water.py
```
