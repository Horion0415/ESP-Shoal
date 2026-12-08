# ESP-Shoal

A **1024 × 600** freshwater aquarium for ESP32-S31, ESP32-P4 and the ESP-GSP desktop simulator. Fish swim through planted cover and sift sand alongside a musk turtle, shrimp and snails. A bull shark sometimes crosses the river mouth. Both boards and the native GSP simulator share a fixed-step C world, perspective-scaled fish and an RGB565 Canvas renderer.

![ESP-Shoal desktop aquarium](docs/preview.jpg)

[Feeding close-ups in slow motion (14 s)](docs/feeding.mp4) · [Courtship, fry and a river visitor (26 s)](docs/aquarium.mp4)

## Run the simulator

Install Python 3.10 or newer with venv and pip, Git, CMake 3.22 or newer, and a C compiler. The first run downloads the official GSP 1.12.1 simulator, GSPC 0.13.0, and the pinned public C bridge.

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

The browser viewer targets 60 FPS. Turn on the **3×** lens and point at a fish while feeding. Press Ctrl+C in the terminal to stop. To try eleven fish at 30 FPS with a repeatable seed, run

```sh
python3 simulator/run.py --school-size 10 --seed 42 --port 0 --fps 30
```

## Play

Tap the three controls at the top left to cycle the habitat, stock and interaction. In shallow water, watch a cory lower its mouth to the sand and send grains upward. Fish brush rooted leaves aside. A tap sends a damped disturbance across nearby leaf tips and sunlit surfaces.

| Control | Choices |
| --- | --- |
| Habitat | Planted driftwood, white-sand riverbank, tannin-stained blackwater |
| Stock | A mixed community or six species-focused groups: neon tetra, cherry barb, harlequin rasbora, honey gourami, bronze cory and panda cory |
| **FEED** | Tap where you want four pellets to fall. Watch a fish open its jaw, draw a pellet to its lips and close its mouth. Settled food can attract shrimp. |
| **KNOCK** | Tap the glass near an animal. Fish dart toward cover, shrimp flick away and a nearby turtle dives. |
| **FORAGE** | Get eight pellets eaten in 45 seconds. Tap again after the round to restart. |

### Watch a brood grow

In **MIXED** or **NEON**, feed several red-and-blue neon tetras and leave the glass quiet. Once a mature male and female have both eaten, they approach the same plant. Follow the badge from **COURTING** through **EGGS**, **LARVAE** and **FRY**. Under the accelerated clock, eggs take 32 seconds to hatch, larvae start swimming after another 14 seconds, and up to two juveniles join the school 34 seconds later. A brief **SCHOOL** count confirms their arrival. Each habitat keeps its own young when you switch scenes. A restart starts a new aquarium.

A tank can hold 16 swimming fish, with up to four recruited young per habitat. Revisit the **BRONZE** stock after raising a brood there to discover a pale albino bronze cory. Earlier visits have a one-in-sixteen chance of including this colour morph. To see the rare visitor, watch **RIVER**, or select **KNOCK** and tap the upper-right open water three times in quick succession. The bull shark crosses the far channel for about 16 seconds. These habitats are imagined exhibits. Bull sharks do enter real estuaries and rivers. [Florida Museum species account](https://www.floridamuseum.ufl.edu/discover-fish/species-profiles/bull-shark/)

## Build for a board

Activate the ESP-IDF revision listed for your board below. The project declares `espressif/esp-gsp: "^1.12.1"` and includes a dependency lock for each target. The Canvas submits frames through GSP's ESP-LCD adapter. [Component Registry](https://components.espressif.com/components/espressif/esp-gsp)

| IDF target | Board | Panel | Tested ESP-IDF |
| --- | --- | --- | --- |
| `esp32p4` | ESP32-P4 v3.1 | EK79007, two-lane MIPI-DSI | [release/v6.1 at 1c8a2fe](https://github.com/espressif/esp-idf/commit/1c8a2feb8132737d08425a00a05b729c861c32e6) |
| `esp32s31` | ESP32-S31-HMI-Series | HX8282, parallel RGB | [v6.1](https://github.com/espressif/esp-idf/releases/tag/v6.1) |

```sh
python -m pip install esp-gsp-tools==0.1.2
idf.py set-target esp32p4
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

ESP-IDF v6.1 lists the S31 as a preview target. In a fresh checkout, run:

```sh
idf.py --preview set-target esp32s31
idf.py --preview build
idf.py --preview -p /dev/ttyUSB0 flash monitor
```

Use the UART port for your board. A full flash installs the project's bootloader, partition table and application. The factory slot is `0x7f0000` bytes on a 16 MB flash configuration. Use `idf.py menuconfig` → **ESP-Shoal** to change the animation target. Serial commands include `scene`, `stock`, `mode`, `feed 500 180`, `startle 500 180`, `rate 30` and `rate 60`.

The S31 defaults to triple-buffered partition rendering and a 36 MHz RGB pixel clock. LCD DMA uses 128-byte bursts with bounce buffers disabled. Code and read-only assets use PSRAM XIP. To update an existing S31 configuration, select **Triple-buffered partition rendering** and set **HX8282 pixel clock** to 36 in the ESP-Shoal menu. Double-buffered dirty-area rendering at 40 MHz is also available. The P4 uses MIPI-DSI and two 48-line GSP draw buffers.

### Measured frame rates

The stock aquarium runs at 1024 × 600 with a 60 FPS target. Each board ran eleven 10-second windows across three habitats, including repeated feeding and a shark encounter.

| Platform | Measured FPS | Workload |
| --- | ---: | --- |
| GSP desktop simulator | 56.53–56.92 | Three sets of 500 consecutive frames received on localhost in mixed driftwood. No gaps in the frame sequence. |
| ESP32-P4 | 53.08–59.92 | Dense driftwood feeding ran at 59.46–59.82. The two river windows with the shark ran at 54.16 and 53.08. |
| ESP32-S31 | 42.08–42.26 | Dense driftwood feeding ran at 42.18–42.19. The 95th-percentile frame interval was 24 ms in all eleven windows. |

Board FPS counts completed GSP frames. S31 VSYNC measured 42.09–42.28 Hz at the pin, with zero reported underruns. Optical FPS was not measured.

## Make it yours

Open the repository in Codex and invoke `$esp-shoal-diy` to change a fish or habitat. The English [DIY skill](.agents/skills/esp-shoal-diy/SKILL.md) is also a standalone guide. To replay feeding and capture native PNGs in a new report directory, run

```sh
python3 simulator/run.py --scenario simulator/scenarios/feeding.json --report-dir /tmp/shoal-feeding
```

| Change | Entry point |
| --- | --- |
| Species mix, speed and schooling traits | [Fish catalog](components/shoal_core/shoal_catalog.c) |
| Swimming and food capture | [Movement](components/shoal_core/shoal.c) and [feeding](components/shoal_core/shoal_feeding.c) |
| Bottom dwellers, plant contacts and depth layers | [Benthic life](components/shoal_core/shoal_life.c) |
| Turtle, river visitor and other wildlife | [Fauna](components/shoal_core/shoal_fauna.c) and [sprite sources](assets/fauna/README.md) |
| Nest sites, life stages and carrying capacity | [Habitat ecology](components/shoal_core/shoal_ecology.c) |
| Leaf motion and underwater lighting | [Animation](components/shoal_core/shoal_water.c) and [editable leaf paths and light masks](tools/pack_water.py) |
| Depth, occlusion or the tank controls | [RGB565 renderer](components/shoal_core/shoal_render.c) |
| Artwork | [Asset guide](assets/README.md) |
| New display or input hardware | [LCD adapter](main/shoal_display.c) and [touch driver](main/shoal_touch.c) |

When adding art, check the free space reported by `idf.py build`. With the stock assets, the shipped [factory partition](partitions.csv) has about 156 KiB free on S31 and 169 KiB on P4.

Both frontends compile [the same GSP scene](scenes/aquarium.json). Each advances the world at 60 fixed steps per second and redraws changed areas. The browser displays GSPF frames and forwards pointer input. The [session launcher](simulator/gsp_session.py) can run other native GSP backends with the official viewer.

Run the host regression for feeding, breeding, habitat residency, the river encounter, occlusion and partial redraws.

```sh
cmake -S tests -B /tmp/shoal-tests
cmake --build /tmp/shoal-tests
ctest --test-dir /tmp/shoal-tests --output-on-failure
```

## License

Project code and original artwork are provided under [Apache-2.0](LICENSE). ESP-GSP and its tools retain the [upstream Espressif product license](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE).
