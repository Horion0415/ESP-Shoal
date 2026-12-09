# ESP-Shoal

An interactive 1024 × 600 aquarium built on ESP-GSP. Its four freshwater and reef habitats are home to schooling fish, shrimp, snails and turtles. Studio and the firmware share the same C simulation and RGB565 renderer. [Watch the fish swim](docs/swimming.mp4).

![Fish swimming around driftwood in a planted aquarium](docs/preview-showcase.jpg)

## Run in Studio

Install Python 3.10+, with pip and venv, Git, CMake 3.22+ and a C compiler. The first launch downloads Espressif’s simulator and build tools.

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

Click the water to feed the fish, drag to lure them, or switch to **Knock** and tap near a plant. Use the workbench to change habitats, compose a school or track an individual fish.

### Connect a board

Install `pyserial` in the Python environment running Studio. In **SD / DIY → USB**, refresh the ports and connect the board, or launch with `python3 simulator/run.py --device PORT`. A tap or drag on the physical panel is replayed in Studio. Start both aquariums with the same habitat and controls for matching interactions. Older aquarium firmware forwards taps only.

**Push GSP layout** compiles your scene and sends it over USB into board memory. Edit [the aquarium scene](scenes/aquarium.json), or pass `--layout FILE`. Keep the `habitat` draw canvas at its original bounds. Studio shows when the board activates the layout. Restarting restores the built-in scene. Use **Export SD Pack** to install fish and habitat artwork separately.

## Make it yours

- **Artwork and behavior.** Edit a fish or habitat, rebuild the pack and preview it in Studio. [Asset guide](assets/README.md)
- **Hardware.** Use the shared simulation with your display, touch and storage drivers. ESP32-P4 and ESP32-S31 are the included reference ports. [Porting guide](docs/porting.md)
- **Agent-assisted DIY.** Open this checkout in Codex and try `$esp-shoal-diy Make a freshwater preset with neon tetras, cherry barbs and a panda cory. Preview it in Studio.` [DIY skill and recipes](.agents/skills/esp-shoal-diy/SKILL.md)

## License

The code and original artwork use [Apache-2.0](LICENSE). ESP-GSP and its tools have their own [upstream license](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE).
