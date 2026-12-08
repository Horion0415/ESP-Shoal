# ESP-Shoal

A planted freshwater aquarium for ESP32-S31 and ESP32-P4. Fish turn, school and forage in three dimensions. Cherry shrimp search the substrate, nerite snails graze, and individual leaves bend in the current. Light follows the contours of the sand and rocks. A fixed camera, depth masks and multi-angle fish sprites give the tank depth. The simulator and both boards run the same C simulation and RGB565 renderer on a **1024 × 600** ESP-GSP Canvas.

![ESP-Shoal desktop aquarium](docs/preview.jpg)

[Watch the aquarium in motion](docs/aquarium.mp4).

## Run the simulator

Install Python 3.10 or newer with venv and pip, Git, CMake 3.22 or newer, and a C compiler. The first run downloads the official GSP 1.12.1 simulator, GSPC 0.13.0, and the pinned public C bridge.

```sh
git clone https://github.com/Horion0415/ESP-Shoal.git
cd ESP-Shoal
python3 simulator/run.py
```

The viewer opens in your browser and requests 60 FPS. Press Ctrl+C to stop it. Try eleven fish with a repeatable seed, or select a 30 FPS session.

```sh
python3 simulator/run.py --school-size 10 --seed 42 --port 0 --fps 30
```

## Play

Tap the three controls at the top left to cycle the habitat, stock and interaction. The desktop viewer also has controls below the tank.

| Control | Choices |
| --- | --- |
| Habitat | Planted driftwood, white-sand riverbank, tannin-stained blackwater |
| Stock | A mixed community or six species-focused groups: neon tetra, cherry barb, harlequin rasbora, honey gourami, bronze cory and panda cory |
| **FEED** | Tap where you want four pellets to fall. Watch fish approach or let shrimp find them near the bed. |
| **KNOCK** | Tap the glass near an animal. Nearby fish scatter and shrimp flick away. |
| **FORAGE** | Get eight pellets eaten in 45 seconds. Tap again after the round to restart. |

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

Measurements use the stock 1024 × 600 aquarium and a 60 FPS target. Board ranges cover two cycles through all three habitats with feeding and startle input.

| Platform | Measured FPS | Measurement |
| --- | ---: | --- |
| GSP desktop simulator | 58.74 | 500 consecutive GSPF frames received on localhost in the mixed driftwood tank |
| ESP32-P4 | 59.41–59.94 | Completed GSP frames in 10-second windows |
| ESP32-S31 | 41.97–42.25 | Completed GSP frames with a 36 MHz RGB clock. The 95th-percentile frame interval was 24 ms in every 60 FPS window. |

These figures measure software throughput. The S31 panel scans at approximately 42.2 Hz, measured at its VSYNC pin. Optical FPS was not measured.

## Make it yours

| Change | Entry point |
| --- | --- |
| Species mix, speed and schooling traits | [Fish catalog](components/shoal_core/shoal_catalog.c) |
| Swimming, feeding and game rules | [Simulation](components/shoal_core/shoal.c) |
| Shrimp, snails and plants | [Benthic life](components/shoal_core/shoal_life.c) |
| Leaf motion and underwater lighting | [Animation](components/shoal_core/shoal_water.c) and [editable leaf paths and light masks](tools/pack_water.py) |
| Depth, occlusion or the tank controls | [RGB565 renderer](components/shoal_core/shoal_render.c) |
| Artwork | [Asset guide](assets/README.md) |
| New display or input hardware | [LCD adapter](main/shoal_display.c) and [touch driver](main/shoal_touch.c) |

When adding art, check the free space reported by `idf.py build`. With the stock assets, the shipped [factory partition](partitions.csv) has about 380 KiB free on S31 and 393 KiB on P4.

Both frontends compile [the same GSP scene](scenes/aquarium.json). The browser displays GSPF frames from the official simulator and sends pointer events to its C backend. The device binds the same renderer to a direct-draw Canvas. Its damage tracker submits the old and new bounds of moving objects, so the GSP presenter can keep the rest of the tank in its framebuffer. Fish advance in fixed 1/60-second steps. Water effects update in staggered patches, independently of the fish and the LCD scan rate.

Run the host regression for feeding, occlusion, fixed substrate geometry and partial redraws.

```sh
cmake -S tests -B /tmp/shoal-tests
cmake --build /tmp/shoal-tests
ctest --test-dir /tmp/shoal-tests --output-on-failure
```

## License

Project code and original artwork are provided under [Apache-2.0](LICENSE). ESP-GSP and its tools retain the [upstream Espressif product license](https://github.com/espressif/esp-gsp/blob/53a328e0ab772480137dabb6a9ac11aaa04b7222/LICENSE).
