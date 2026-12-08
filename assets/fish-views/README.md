# Fish turning references

Each transparent PNG contains six original AI-generated views of its species. The top row approaches the viewer. The bottom row departs. Columns turn from head-on or tail-on toward the right flank at approximately 0°, 18° and 36° from the lens axis. Keep fins, barbels and gourami feelers inside their cells.

Edit a source sheet or the matching side portrait in the parent directory, then run `python tools/pack_fish.py` from the repository root with NumPy and Pillow installed. The packer uses the side portrait for its 256-color palette. A phase-dependent warp articulates the pectoral and caudal fins before packing the angled views into the same eight phases used for the flank. The SHL4 atlas also stores nine alpha-weighted centerline samples per frame. The renderer uses these to align adjacent turns and tail strokes with one texture lookup per pixel. SHL3 packs still load with a straight centerline.
