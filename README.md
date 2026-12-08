# ESP-Shoal v2

A **1024 × 600** biomimetic freshwater & marine coral reef aquarium for **ESP32-P4**, **ESP32-S31**, and **ESP-Shoal Studio**, a desktop aquarium built on the official ESP-GSP simulator.

The boards and Studio run the same fixed-step C simulation and RGB565 renderer. Depth-dependent lighting, soft foreground occlusion, shadows and multi-view fish give the tank its sense of depth. All four stock habitats include animated background patches. The aquarium loads its habitat and fish artwork from a FAT32 microSD pack.

![ESP-Shoal v2 Wood Showcase](docs/preview-showcase.jpg)
![ESP-Shoal v2 Coral Reef](docs/preview-reef.jpg)

## Highlights

- **4 Living Habitats**: Planted Driftwood (`WOOD`), White-Sand Riverbank (`RIVER`), Tannin Blackwater (`AMBER`), and **Tropical Coral Reef (`REEF`)**.
- **18 High-Detail Fish Species** (6 classic + 12 3D-normal-lit showcase/marine): Red Turquoise Discus, Altum Angelfish, Halfmoon Betta, Electric Blue Ram, Kohaku Koi, Golden Bristlenose Pleco, Ocellaris Clownfish, Moorish Idol, Mandarin Dragonet, Regal Blue Tang, Hawaiian Yellow Tang, Lyretail Anthias, Neon Tetra, Cherry Barb, Harlequin Rasbora, Honey Gourami, Bronze Cory (with albino morph), and Panda Cory.
- **Rich Ecosystem Wildlife**: Common Musk Turtle, Red-Claw Freshwater Stream Crab, Cherry Shrimp, Bamboo Filter Shrimp, Horned Nerite & Malaysian Trumpet Snails, Bull Shark (river estuary visitor), plus Reef-native **Green Sea Turtle**, **Rose Bubble-Tip Sea Anemones** (Clownfish nestling hosts), pulsing bioluminescent **Moon Jellyfish**, and gliding **Blue-Spotted Ribbontail Stingray** (reef visitor).
- **Swimming.** Schooling fish alternate tail beats and coasting. Bottom dwellers search along the substrate, grazers pause to peck and move on, and clownfish make short excursions from their host. [Watch the angelfish comparison](docs/swimming.mp4).
- **Interaction.** Offer pellets, flakes, wafers or live food. Press and drag to lure fish to the front glass. In `KNOCK` mode, tap near a freshwater plant to bend its leaves. The current carries particles, fish, food and bubbles as the pump changes speed.
- **Tank controls.** Set the light cycle, diffuser and algae, compose a stock of up to 24 fish, and save it to microSD.

## Run ESP-Shoal Studio (Desktop Simulator)

Install Python 3.10+ with `venv` and `pip`, Git, CMake 3.22+, and a C compiler. First run fetches Espressif's official GSP 1.12.1 simulator, GSPC 0.13.0, and the pinned C bridge.

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

ESP-Shoal Studio launches the native GSP backend with a live workbench:
- **Habitat & Optics**: instant scene/stock switching, circadian time scrubber, water current slider, diffuser bubbles, algae ecosystem, 4 food kinds, rare visitor & breeding triggers.
- **Species Composer**: drop any of the 18 species into the live tank, remove individuals, or lock the **3× / 5× tracking lens** onto a swimming fish.
- **Playback & Profiler**: pause, `+1F`/`+5F` single-step, `0.25×`–`4×` speed, depth/terrain/vector overlays, live GSP dirty-rect heatmap, and draw-time / dirty-area budget gauges.
- **SD Card & DIY**: hot-reload edited packs, save/load tank state, and export a validated copy for microSD. Studio uses a fresh directory on repeat exports and keeps personal saves separate.

## Build & Deploy to Boards (with 4-bit microSD)

Both boards mount a FAT32 microSD card at `/sdcard` and load the pack from `/sdcard/shoal/` into PSRAM. Activate the ESP-IDF revision for your board and install the GSP tools in that environment.

| Target | Board | Panel | microSD (4-bit SDMMC, 40 MHz) | Tested ESP-IDF |
| --- | --- | --- | --- | --- |
| `esp32p4` | ESP32-P4 Function EV Board v3.1 | EK79007, 2-lane MIPI-DSI | Slot 0 IO MUX (`CLK=43 CMD=44 D0..3=39..42`), on-chip LDO4 | `release/v6.1` ([1c8a2fe](https://github.com/espressif/esp-idf/commit/1c8a2feb8132737d08425a00a05b729c861c32e6)) |
| `esp32s31` | ESP32-S31-HMI-Series | HX8282, 16-bit parallel RGB | Slot 0 (`CLK=24 CMD=25 D0..3=20..23`, `PWR=GPIO39L`) | [v6.1 tag](https://github.com/espressif/esp-idf/releases/tag/v6.1) (`fff9895`) |

```sh
python -m pip install esp-gsp-tools==0.1.2

# ESP32-P4
idf.py set-target esp32p4
idf.py build flash

# ESP32-S31 (preview target in ESP-IDF v6.1)
idf.py --preview set-target esp32s31
idf.py --preview build flash
```

### Optional embedded artwork

On a 16 MB board, the Flash profile embeds the three legacy freshwater habitats and six fish species in a 9 MiB factory partition. It can display those assets without a card. Build the profile in a separate directory. Installing it requires the matching partition table. The P4 and S31 Flash-profile builds at `5ce4530` left about 884 and 869 KiB free in this slot, respectively.

```sh
# ESP32-P4
idf.py -B build-flash -D SDKCONFIG=build-flash/sdkconfig -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.flash' -D IDF_TARGET=esp32p4 build

# ESP32-S31
idf.py --preview -B build-flash-s31 -D SDKCONFIG=build-flash-s31/sdkconfig -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.flash' -D IDF_TARGET=esp32s31 build
```

### Sync the v2 Asset Pack to microSD

Copy the contents of `assets/v2/` to `/shoal/` at the card root. To sync over serial instead, use the port for your board and install `pyserial` if you are outside the ESP-IDF Python environment.

```sh
# ESP32-P4 (USB-Serial/JTAG)
python3 tools/sync_sdcard.py --port /dev/ttyACM4 --pack assets/v2

# ESP32-S31 (UART with temporary baud boost)
python3 tools/sync_sdcard.py --port /dev/ttyUSB2 --fast-baud 921600 --pack assets/v2
```

Serial commands include `scene [n]`, `stock [n]`, `mode`, `food 0..3`, `light 0..4`, `diffuser 0/1`, `algae 0/1`, `visitor`, `breed`, `spawn N`, `hud 0/1`, `feed x y`, `startle x y`, `cam x y`, `parallax 0/1`, `save`, `load`, `sdinfo`, `sdls`, `sdreload`, `rate 30/60`, and `pclk M` (S31).

### Measured frame rates

Both boards ran the stock 1024 × 600 SD pack with a 60 FPS target. The first two columns use the same eight-fish MIXED stock, daylight and a centered camera. Each cell covers one complete 10-second window after the scene transition on firmware `d9fc44d`. The night run also includes a feeding command.

| Board | Driftwood, MIXED | Reef, MIXED | Reef at night, marine stock, moving camera and visitor |
| --- | ---: | ---: | ---: |
| ESP32-P4 | 36.86 FPS | 28.36 FPS | 18.33 FPS |
| ESP32-S31 | 32.67 FPS | 25.18 FPS | 16.66 FPS |

FPS counts completed GSP frames. The S31 panel measured about 42.2 Hz at VSYNC with a 36 MHz pixel clock, 128-byte DMA bursts, bounce buffers disabled and PSRAM XIP enabled. Optical FPS was not measured.

## Make It Yours (DIY)

See [the DIY skill](.agents/skills/esp-shoal-diy/SKILL.md) and [the asset guide](assets/README.md). Rebuild the stock pack in a Python virtual environment. Use `--still` when replacing a video-backed habitat with a still photograph. To supply your own loops, use `--cinemagraph-dir PATH` and install FFmpeg.

```sh
python -m pip install -r tools/requirements.txt
python tools/pack_fauna.py
python tools/pack_shoal.py
```

Run the host regressions and a native GSP feeding replay (choose a new report directory for each run).

```sh
cmake -S tests -B build-host
cmake --build build-host
ctest --test-dir build-host --output-on-failure
python3 simulator/run.py --scenario simulator/scenarios/feeding.json --report-dir reports/feeding
```

## License

Project code and original artwork are provided under [Apache-2.0](LICENSE). ESP-GSP and its tools retain the [upstream Espressif product license](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE).
