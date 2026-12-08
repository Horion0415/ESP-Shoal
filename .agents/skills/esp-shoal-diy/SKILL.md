---
name: esp-shoal-diy
description: Customize ESP-Shoal fish, habitats and aquarium behavior, preview changes in Studio, or export an artwork pack to microSD.
---

# ESP-Shoal DIY

Run commands from the repository root.

1. For artwork or species traits, follow the [asset guide](../../../assets/README.md). For movement, feeding or habitat interactions, edit the relevant module in [shoal_core](../../../components/shoal_core/).
2. Launch `python3 simulator/run.py`. Select the affected habitat and stock. Track one fish at normal speed, then use pause and single-step to inspect a turn, contact or bite.
3. Run `python3 simulator/run.py --prepare` for pack changes and the [host tests](../../../docs/porting.md) for behavior changes. Use Studio’s SD export for artwork or the [porting guide](../../../docs/porting.md) for firmware.
