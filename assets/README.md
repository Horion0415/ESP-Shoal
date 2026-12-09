# Aquarium assets

Studio opens [pack/](pack/) directly. For microSD, copy its contents to `/shoal/` on a FAT32 card so the index is at `/shoal/pack.bin`.

## Customize

- **Fish.** Add a right-facing transparent PNG and append its traits to `SPECIES_CATALOG` in [pack_shoal.py](../tools/pack_shoal.py). Keep existing indices when editing the schools in `STOCKS_CATALOG`.
- **Turns.** For custom views, add a transparent 3 × 2 sheet with the same filename under [fish-views/](fish-views/). Use approaching views above and departing views below. In each row, go from axial at left to right-facing oblique at right. Empty cells use the flank texture. Set eight mouth landmarks in atlas pixels if feeding needs adjustment.
- **Habitats.** Edit current and lighting in `HABITATS_CATALOG`. The default build reuses each packed video with its matching plate, mask and depth. Use `--still` to bake the 1024 × 600 JPEGs, or `--cinemagraph-dir DIR` to bake new videos with FFmpeg. Name the four loops `wood_cinemagraph.mp4`, `river_cinemagraph.mp4`, `amber_cinemagraph.mp4` and `reef_cinemagraph.mp4`. Add `--habitats-only` to reuse existing packed fish.
- **Wildlife.** After editing [fauna/](fauna/) or [life/](life/), run the corresponding `tools/pack_fauna.py` or `tools/pack_life.py` and rebuild the renderer.

## Build and inspect

From the repository root, in a Python virtual environment, run

```sh
python -m pip install -r tools/requirements.txt
python tools/pack_shoal.py
python simulator/run.py --prepare
```

Run `python tools/pack_fish.py` to update the embedded six-fish atlas. Launch Studio or choose **Reload** to inspect the pack. **Export SD Pack** copies it to an empty directory.
