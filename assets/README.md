# Aquarium assets

Studio reads [pack/](pack/) directly. To use the same artwork on a board, copy the **contents** of that directory to `/shoal/` on a FAT32 microSD card. The card should contain `/shoal/pack.bin`.

## Edit the pack

- **Fish.** Start with a right-facing transparent PNG. In [pack_shoal.py](../tools/pack_shoal.py), edit its entry in `SPECIES_CATALOG` to set its swimming traits, preferred depth and food. `STOCKS_CATALOG` groups species into schools. Append new species to preserve existing indices.
- **Habitats.** Supply a 1024 × 600 backdrop and edit `HABITATS_CATALOG` for the current, lighting and substrate. The default build keeps the supplied animation loops. Use `--still` to replace them with stills, or `--cinemagraph-dir DIR` with FFmpeg and one `<id>_cinemagraph.mp4` per habitat.
- **Wildlife.** Artwork in [fauna/](fauna/) and [life/](life/) is compiled into the renderer. After editing it, run the matching `tools/pack_fauna.py` or `tools/pack_life.py` and rebuild. The six-view sheets in [fish-views/](fish-views/) show approaching fish on the top row and departing fish below.

From the repository root, in a Python virtual environment:

```sh
python -m pip install -r tools/requirements.txt
python tools/pack_shoal.py
python simulator/run.py --prepare
```

Launch Studio or choose **Reload** in an open session to inspect the result. Use **Export SD Pack** to copy the checked artwork to an empty directory.
