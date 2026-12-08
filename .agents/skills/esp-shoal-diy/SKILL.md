---
name: esp-shoal-diy
description: Customize ESP-Shoal fish, habitats or interactions and review them in the project's native GSP simulator. Use for aquarium forks, artwork changes and simulator-based DIY development.
---

# ESP-Shoal DIY

Run commands from the repository root. Open the [aquarium guide](../../../README.md) for controls and board profiles.

- **Change the stock or its behaviour.** Edit `components/shoal_core/shoal_catalog.c` for species traits and mixes. Feeding lives in `shoal_feeding.c`, broods in `shoal_ecology.c`. Keep world updates in the fixed simulation step. A draw callback can run several times for different parts of one frame.
- **Replace artwork.** Follow the [asset guide](../../../assets/README.md) and repack only the affected material. Match the atlas species order, lip landmarks and neutral body pose. For a new habitat, align its RGB565 plate, occlusion mask, rooted plants and depth-dependent substrate. A moving object needs both its old and new bounds in the damage tracker.
- **Preview an edit.** Run `python3 simulator/run.py --seed 42 --port 0`. Open the printed URL, feed near a fish and use the 3× lens to inspect its lips, fins and silhouette through a turn. A cloned pack can be previewed with `--assets-dir PATH`. Use `--prepare --assets-dir PATH` for an offline check with the native asset loader.
- **Record a repeatable interaction.** Copy [the feeding scenario](../../../simulator/scenarios/feeding.json), edit its native 1024 × 600 tap coordinates and wait frames, then run `python3 simulator/run.py --scenario PATH --report-dir NEW_DIR`. Inspect the PNGs and GSP report. For simulation or compositing changes also run the host regression from the aquarium guide.
- **Reuse the simulator.** Import `Backend` and `open_session` from `simulator.gsp_session`. Prepare a CMake project and its `gsp_add_backend` target, call `backend.build()`, then use `with open_session(backend, manifest, asset_dir=path) as (info, host, app)`. The official viewer is at `info["browser"]`; the application's web controls are optional.
