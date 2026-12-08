# Porting ESP-Shoal

The [simulation and renderer](../components/shoal_core/) run on the host and the device. The stock assets and [GSP scene](../scenes/aquarium.json) use a 1024 × 600 RGB565 canvas.

## Run a reference port

Activate the ESP-IDF environment for your target. The P4 Function EV Board and S31 HMI reference ports were tested with [ESP-IDF release/v6.1 for P4](https://github.com/espressif/esp-idf/commit/1c8a2feb8132737d08425a00a05b729c861c32e6) and [ESP-IDF v6.1 for S31](https://github.com/espressif/esp-idf/releases/tag/v6.1). Prepare the [microSD pack](../assets/README.md), then run:

```sh
python -m pip install esp-gsp-tools==0.1.2
idf.py set-target esp32p4
idf.py build flash monitor
```

For S31, use `idf.py --preview set-target esp32s31` and `idf.py --preview build flash monitor`. The optional [embedded artwork configuration](../sdkconfig.flash) includes a smaller freshwater collection and uses [its own partition table](../partitions-flash.csv).

## Adapt another board

1. Implement panel setup in [shoal_display.c](../main/shoal_display.c). Pass the panel and buffer configuration to the GSP presenter. Map touch coordinates to the canvas in [shoal_touch.c](../main/shoal_touch.c).
2. Mount storage in [shoal_sdcard.c](../main/shoal_sdcard.c). The [application](../main/app_main.c) opens the pack and selects which assets to cache in PSRAM.
3. For a new chip, extend [SUPPORTED_TARGETS](../CMakeLists.txt), select the drivers in the [component manifest](../main/idf_component.yml) and [build file](../main/CMakeLists.txt), and supply the target’s SDK defaults.

Run the shared regressions on the host before checking display, touch and storage on the device:

```sh
cmake -S tests -B build-host
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```
