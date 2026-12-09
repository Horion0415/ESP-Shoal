# ESP-Shoal

An interactive 1024 × 600 aquarium built on ESP-GSP. Its four freshwater and reef habitats are home to schooling fish, shrimp, snails and turtles. Studio and the firmware share the same C simulation and RGB565 renderer. [Watch the fish swim](docs/swimming.mp4).

![Fish swimming around driftwood in a planted aquarium](docs/preview-showcase.jpg)

## Run in Studio

Install Python 3.10+ with pip and venv, Git, CMake 3.22+ and a C compiler. Studio downloads the GSP tools on first launch and opens the aquarium in your browser.

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

Click the water to feed the fish or drag to lure them. Tap the habitat name at the top left to switch scenery. Open the **Studio** workbench to add fish, adjust the current or track an individual.

### Connect a board

1. Flash the firmware and close the serial monitor to free the USB port. [Build and flash](docs/porting.md#build-a-reference-port)
2. In the Python environment you use for Studio, run `python3 -m pip install pyserial`. Launch Studio and select the board under **SD / DIY** (`SD 卡与 DIY 导出`) → **USB**. Click **Connect** (`连接`). Start both tanks in the same habitat, then tap the habitat name on the board to see Studio switch with it.
3. To change the interface, edit [the aquarium scene](scenes/aquarium.json). Keep the full-size `habitat` draw canvas. Click **Push GSP layout** (`推送 GSP 布局`) and wait for `Layout active`. USB loads the layout into RAM. Rebooting restores the built-in scene.

To preselect a port or push a different scene file, launch with `python3 simulator/run.py --device PORT --layout FILE`.

### Load fish and habitats

Copy the contents of [assets/pack/](assets/pack/) into `/shoal/` on a FAT32 card. Check that `/shoal/pack.bin` exists, insert the card and restart the board. For a custom pack, launch Studio with `--assets-dir PATH` and use **Export SD Pack** to write it to a new or empty `shoal` directory on the card.

## Make it yours

- **Artwork and behavior.** Edit a fish or habitat, rebuild the pack and preview it in Studio. [Asset guide](assets/README.md)
- **Porting.** Adapt the display, touch and storage drivers for your board. The reference ports target ESP32-P4 and ESP32-S31. [Porting guide](docs/porting.md)
- **Agent-assisted DIY.** Open this checkout in Codex and try `$esp-shoal-diy Make a freshwater preset with neon tetras, cherry barbs and a panda cory. Preview it in Studio.` [DIY skill and recipes](.agents/skills/esp-shoal-diy/SKILL.md)

## License

The code and original artwork use [Apache-2.0](LICENSE). ESP-GSP and its tools have their own [upstream license](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE).
