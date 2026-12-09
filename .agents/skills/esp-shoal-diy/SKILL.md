---
name: esp-shoal-diy
description: Customize an ESP-Shoal aquarium in GSP Studio. Use for composing schools, making shareable fish or habitat packs, and changing swimming, feeding or wildlife interactions in the shared simulation.
---

# ESP-Shoal DIY

Run commands from the ESP-Shoal repository root. Choose the workflow that produces what the user wants to keep.

| Desired result | Workflow |
| --- | --- |
| A personal tank with existing fish and scenery | Launch `python3 simulator/run.py`. Choose a habitat and stock, then use the species picker and roster to add or remove fish. Adjust light and current. Under **SD / DIY**, save the tank. Load restores the roster and settings from `aquarium.sav` in the selected pack directory. |
| A school preset, a new fish or a custom background others can use | Follow the [pack recipes](references/packs.md). Edit the catalog or source artwork, rebuild the affected resources, then select **Reload** in Studio. |
| A different reaction to food, plants, current or touch | Follow the [interaction recipe](references/interactions.md). The native simulation serves Studio and the device. Restart Studio to build and load C changes. |

## Check the result

Select the edited stock or species. Track one fish in the roster at normal speed, then pause and single-step through a turn or bite. For a scene change, switch away and back. The debug panel shows depth, substrate, draw time and refreshed area.

For a repeatable feeding and scene-switch capture, use an unused report directory. The [scenario](../../../simulator/scenarios/feeding.json) shows the tap coordinates, waits and screenshots to adapt for another interaction.

```sh
python3 simulator/run.py --port 0 --seed 42 --scenario simulator/scenarios/feeding.json --report-dir reports/diy-feeding
```

Inspect the screenshots for the intended change. The bundled scenario asserts canvas visibility. For a pack elsewhere, add `--assets-dir PATH` to the Studio command.

**Export SD Pack** writes `pack.bin` directly inside the destination. Select a new or empty `shoal` directory at the card root, or leave the field blank for a local export. The card should contain `/shoal/pack.bin`. Studio keeps personal saves out of artwork exports. For native code changes on a device, follow the [porting guide](../../../docs/porting.md).

Connect the USB serial port in **SD / DIY**. Tap the board’s habitat selector and check that Studio switches too. After editing the scene, use **Push GSP layout**, wait for activation and repeat the touch check. [USB workflow](../../../README.md#connect-a-board)
