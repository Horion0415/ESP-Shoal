---
name: esp-shoal-diy
description: Customize ESP-Shoal fish, habitats, underwater optics, or interactions, preview them in ESP-Shoal Studio (native GSP simulator), and export ready-to-use microSD packs for ESP32-P4 and ESP32-S31.
---

# ESP-Shoal DIY

Run commands from the repository root. Open [README.md](../../../README.md) for board setup, SD card pinouts and controls.

- **Add or replace fish species (no firmware recompile required).** Drop a clean right-facing transparent RGBA PNG in `assets/`, add its entry to `SPECIES_CATALOG` in `tools/pack_shoal.py` (with flags for `BOTTOM`, `SCHOOLING`, `MARINE`, `SURFACE_BREATHER`, `GLASS_GRAZER`, `ANEMONE_HOST`, `CENTERPIECE`, or `CAN_BREED`), and run `python tools/pack_shoal.py`. Keep existing catalog indices stable. The current runtime supports up to 20 species, 8 habitats and 16 stock presets. Each species compiles into a self-contained `assets/pack/species/<id>.sh5` file with its own canvas size, 256-color palette, lip landmarks and 9-point spine midline.
- **Add or customize habitats and soft depth occlusion.** Place a `1024 × 600` backdrop in `assets/`, configure its water optics (`ambient`, `fog`, `fog_strength`, `caustic_power`, `sun_dx`, `current_vx`, `diffuser`, `is_marine`, `substrate_y`) in `HABITATS_CATALOG` inside `tools/pack_shoal.py`, and generate a soft multi-layer `depth.bin` (high 4 bits = depth layer 0..15, low 4 bits = anti-aliased alpha 0..15). Run `python tools/pack_shoal.py` to emit `assets/pack/habitats/<id>/`.
- **Inspect and tune live in ESP-Shoal Studio.** Run `python3 simulator/run.py`. Open the printed Studio URL to:
  - Toggle **3× / 5× tracking lens** (lock onto any fish in the Roster tab to follow turns, spine bend, shadows and suction feeding);
  - Pause, single-step (`+1F` / `+5F`), or change playback speed (`0.25×`–`4×`);
  - Switch habitats (including Coral Reef), compose custom fish groups up to 24 fish, switch 4 food types, scrub circadian lighting (`AUTO / DAWN / DAY / DUSK / NIGHT`), toggle bubbles/algae, and summon rare visitors (`Bull Shark` / `Blue-Spotted Stingray`);
  - Inspect live GSP dirty-rect heatmaps, depth occlusion overlay, terrain contour, and the desktop backend’s `draw_ms` and dirty area;
  - Click **Hot-Reload** after re-running `tools/pack_shoal.py`, or **Export SD Pack** to publish a checked copy in a new or empty folder. The default rebuild preserves stock motion. Use `--still` for a new still plate or `--cinemagraph-dir PATH` for replacement loops.
- **Deploy DIY packs to ESP32-P4 and ESP32-S31 microSD cards.** Copy `assets/pack/` to `/shoal` on a FAT32 microSD card, or sync over serial using your board’s device path.
  - ESP32-P4: `python3 tools/sync_sdcard.py --port /dev/ttyACM0 --pack assets/pack`
  - ESP32-S31: `python3 tools/sync_sdcard.py --port /dev/ttyUSB0 --fast-baud 921600 --pack assets/pack`
- **Verify regressions.** Run the host tests in the README and `python3 simulator/run.py --prepare` before deploying or submitting changes.
- **Reuse the GSP simulator bridge.** Import `Backend` and `open_session` from `simulator.gsp_session` to launch any CMake `gsp_add_backend` target against Espressif's official GSP simulator.
