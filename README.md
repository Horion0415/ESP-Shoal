# ESP-Shoal v2

A **1024 × 600** biomimetic freshwater & marine coral reef aquarium for **ESP32-P4**, **ESP32-S31**, and the native **ESP-GSP Studio** desktop simulator.

Every creature is optically fused into the water column via per-entity Beer-Lambert depth absorption, habitat ambient transmission, 4-point local background bounce coupling, real-time height-attenuated substrate cast shadows, multi-layer soft-feathered depth occlusion, continuous C/S spine curvature, and 60 Hz Voronoi scrolling caustics. Full v2 packs load on demand from **4-bit SDMMC microSD** cards so firmware stays lean (~1.7 MB, 79% partition free) and users can add new fish or habitats without recompiling.

![ESP-Shoal v2 Wood Showcase](docs/preview-showcase.jpg)
![ESP-Shoal v2 Coral Reef](docs/preview-reef.jpg)

## Highlights

- **4 Living Habitats**: Planted Driftwood (`WOOD`), White-Sand Riverbank (`RIVER`), Tannin Blackwater (`AMBER`), and **Tropical Coral Reef (`REEF`)**.
- **18 High-Detail Fish Species** (6 classic + 12 3D-normal-lit showcase/marine): Red Turquoise Discus, Altum Angelfish, Halfmoon Betta, Electric Blue Ram, Kohaku Koi, Golden Bristlenose Pleco, Ocellaris Clownfish, Moorish Idol, Mandarin Dragonet, Regal Blue Tang, Hawaiian Yellow Tang, Lyretail Anthias, Neon Tetra, Cherry Barb, Harlequin Rasbora, Honey Gourami, Bronze Cory (with albino morph), and Panda Cory.
- **Rich Ecosystem Wildlife**: Common Musk Turtle, Red-Claw Freshwater Stream Crab, Cherry Shrimp, Bamboo Filter Shrimp, Horned Nerite & Malaysian Trumpet Snails, Bull Shark (river estuary visitor), plus Reef-native **Green Sea Turtle**, **Rose Bubble-Tip Sea Anemones** (Clownfish nestling hosts), pulsing bioluminescent **Moon Jellyfish**, and gliding **Blue-Spotted Ribbontail Stingray** (reef visitor).
- **Rich Interactions & Living Water**: Live liquid surface wave meniscus, volumetric God-Ray sunbeam lighting on swimming fish, burst-and-coast swimming cadence, Betta/Gourami surface bubble nesting, Clownfish anemone nestling, predator bait-ball evasion, reef cleaner station, 4 food types (`PELLET`, `FLAKE`, `WAFER`, `LIVE` brine shrimp), **press-and-drag glass lure**, circadian lighting (`AUTO / DAWN / DAY / DUSK / NIGHT`), air-stone bubbles, glass micro-algae grazing, custom composition (up to 24 fish), and SD-card persistence.

## Run ESP-Shoal Studio (Desktop Simulator)

Install Python 3.10+ with `venv` and `pip`, Git, CMake 3.22+, and a C compiler. First run fetches Espressif's official GSP 1.12.1 simulator, GSPC 0.13.0, and the pinned C bridge.

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

ESP-Shoal Studio launches the native GSP backend with a live workbench:
- **Habitat & Optics**: instant scene/stock switching, circadian time scrubber, water current slider, diffuser bubbles, algae ecosystem, 4 food kinds, rare visitor & breeding triggers.
- **Species Composer**: drop any of the 14 species into the live tank, remove individuals, or lock the **3× / 5× tracking lens** onto a swimming fish.
- **Playback & Profiler**: pause, `+1F`/`+5F` single-step, `0.25×`–`4×` speed, depth/terrain/vector overlays, live GSP dirty-rect heatmap, and draw-time / dirty-area budget gauges.
- **SD Card & DIY**: hot-reload edited packs, save/load tank state, and one-click export to a FAT32-ready `/sdcard/shoal/` directory.

## Build & Deploy to Boards (with 4-bit microSD)

Both boards mount a FAT32 microSD card at `/sdcard` and load `/sdcard/shoal/` on demand into PSRAM (keeping firmware at ~1.7 MB).

| Target | Board | Panel | microSD (4-bit SDMMC, 40 MHz) | Tested ESP-IDF |
| --- | --- | --- | --- | --- |
| `esp32p4` | ESP32-P4 Function EV Board v3.1 | EK79007, 2-lane MIPI-DSI | Slot 0 IO MUX (`CLK=43 CMD=44 D0..3=39..42`), on-chip LDO4 | `release/v6.1` (`1c8a2fe`) |
| `esp32s31` | ESP32-S31-HMI-Series | HX8282, 16-bit parallel RGB | Slot 0 (`CLK=24 CMD=25 D0..3=20..23`, `PWR=GPIO39L`) | `v6.1` (`fff9895`) |

```sh
# ESP32-P4
idf.py set-target esp32p4
idf.py build flash

# ESP32-S31 (preview target in ESP-IDF v6.1)
idf.py --preview set-target esp32s31
idf.py --preview build flash
```

### Sync the v2 Asset Pack to microSD

Copy `assets/v2/` to `/shoal` on your FAT32 microSD card, or sync directly over USB/UART without unplugging the card:

```sh
# ESP32-P4 (USB-Serial/JTAG, ~375 KiB/s)
python3 tools/sync_sdcard.py --port /dev/ttyACM4 --pack assets/v2

# ESP32-S31 (UART with temporary 921600 baud boost, ~80 KiB/s)
python3 tools/sync_sdcard.py --port /dev/ttyUSB2 --fast-baud 921600 --pack assets/v2
```

Serial commands include `scene [n]`, `stock [n]`, `mode`, `food 0..3`, `light 0..4`, `diffuser 0/1`, `algae 0/1`, `visitor`, `breed`, `spawn N`, `hud 0/1`, `feed x y`, `startle x y`, `save`, `load`, `sdinfo`, `sdls`, `sdreload`, `rate 30/60`, and `pclk M` (S31).

### Measured Hardware Performance (1024 × 600, 18-Species 3D-Lit SD Pack)

| Platform | Wood Mixed (8 fish) | Wood Exotic (Discus/Angel/Ram/Betta/Pleco) | Coral Reef Day + Sea Turtle/Stingray | Coral Reef Night (Moonlight) | Free PSRAM |
| --- | ---: | ---: | ---: | ---: | ---: |
| **ESP32-P4** (MIPI-DSI) | **51.62 FPS** (`draw 11.2 ms`) | **38.62 FPS** (`draw 16.3 ms`) | **32.99 FPS** (`draw 18.7 ms`) | **38.77 FPS** (`draw 16.6 ms`) | **11.7–13.6 MB** |
| **ESP32-S31** (RGB 36 MHz) | **42.15 FPS** (`draw 13.9 ms`) | **37.43 FPS** (`draw 19.0 ms`) | **31.8–32.0 FPS** (`draw 20.0 ms`) | **33.38 FPS** (`draw 22.2 ms`) | **2.6–5.3 MB** |

S31 runs at 36 MHz RGB PCLK (42.2 Hz VSYNC), DMA burst 128, bounce buffer disabled, PSRAM XIP enabled, with **zero LCD underruns** across all habitats, stock switches, feeding, and circadian transitions.

## Make It Yours (DIY)

See [the DIY skill](.agents/skills/esp-shoal-diy/SKILL.md) and [the asset guide](assets/README.md). To rebuild the full v2 SD pack from editable artwork:

```sh
python -m pip install -r tools/requirements.txt
python tools/pack_fauna.py
python tools/pack_shoal.py
```

Run host regression tests (legacy v1 + feeding + v2 SD pack, soft depth occlusion, circadian grading, save/load):

```sh
cmake -S tests -B build-host
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```

## License

Project code and original artwork are provided under [Apache-2.0](LICENSE). ESP-GSP and its tools retain the [upstream Espressif product license](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE).
