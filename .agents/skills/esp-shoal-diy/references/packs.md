# Fish, school and habitat packs

Use [tools/pack_shoal.py](../../../../tools/pack_shoal.py) as the source of the catalog. The packer writes the binary index used by the engine and the JSON manifest used by Studio. In a Python virtual environment, run `python -m pip install -r tools/requirements.txt` once.

## Make a selectable school

To make a freshwater school of neon tetras and cherry barbs with a panda cory on the bottom, append the following entry to `STOCKS_CATALOG`.

```python
("DAPPLE", [0, 2, 0], 3, 5, 0),
```

The list repeats through the school. Here 0 and 2 are indices in `SPECIES_CATALOG`, 3 is the list length, 5 is the bottom feeder's species index and the final 0 selects freshwater (1 selects marine). Look up indices in the current catalog. Use one to eight members. Append entries to preserve indices used by existing saves.

```sh
python tools/pack_shoal.py --habitats-only
python simulator/run.py --prepare
python simulator/run.py
```

Select Wood and **DAPPLE**. The roster should contain neon tetras, cherry barbs and a panda cory. This packing mode regenerates both indexes and reuses existing fish atlases. A personal save holds the chosen roster. The preset travels with the exported pack.

## Add a fish or change its stroke

1. Put a right-facing fish on transparent pixels in `assets/<id>.png`. Append a `SPECIES_CATALOG` row based on a similar fish. For an existing fish, edit its row in place. Keep IDs unique and within 15 ASCII bytes. Check the [catalog limits](../../../../components/shoal_core/include/shoal.h) before extending it.
2. Use `cruise` for swimming speed, `flex` for body bending, and `layer` for its preferred depth (0 near the surface, 4 near the bottom). Set its food mask by combining pellet (1), flake (2), wafer (4) or live food (8). Start with `None` for automatically placed lips. Use eight explicit lip points for angles 3–10 if food misses the mouth in a turn.
3. Run `python tools/pack_shoal.py` to regenerate the fish atlases, then `python simulator/run.py --prepare`. Reload in Studio and add the fish with the species picker. Track a side-on glide, a turn toward the camera and a bite with compatible food. Check the tail moves while the nose stays steady. Optional six-view sheets work at any atlas tile size. See the [turning-view layout](../../../../assets/README.md#edit-the-pack).

## Change a habitat

- For a current adjustment, change `current_vx` in the habitat's `HABITATS_CATALOG` entry, repack with `--habitats-only`, then reload. Keep the Studio current slider at the same value when comparing two runs.
- The default repack preserves each shipped video loop and its matching plate. To author replacement video, use the [asset guide](../../../../assets/README.md). The `--still` option replaces the loops across the pack with their source JPEGs. Use a separate checkout if experimenting with still artwork.
- For a new sand profile, align the visible floor with `shoal_substrate_height()` in [shoal_ecology.c](../../../../components/shoal_core/shoal_ecology.c). The pack stores `substrate_y`, while feeding and sand sifting currently sample the C height table. Drop a wafer and use the substrate overlay to check where it settles.

When publishing a variant, include the edited source inputs and the matching generated pack files. The stock fixture in [asset_pack_test.c](../../../../tests/asset_pack_test.c) asserts the shipped catalog counts. Validate a separate variant with `--assets-dir PATH --prepare`; update fixture expectations when changing the shipped catalog itself.
