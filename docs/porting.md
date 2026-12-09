# Porting ESP-Shoal

The host and device share the [renderer](../components/shoal_core/) and a 1024 × 600 RGB565 world. The board profile maps it to the panel.

## Run a reference port

Activate the ESP-IDF environment for your target. The P4 Function EV Board and S31 HMI reference ports were tested with [ESP-IDF release/v6.1 for P4](https://github.com/espressif/esp-idf/commit/1c8a2feb8132737d08425a00a05b729c861c32e6) and [ESP-IDF v6.1 for S31](https://github.com/espressif/esp-idf/releases/tag/v6.1). Prepare the [microSD pack](../assets/README.md), then run:

```sh
python -m pip install esp-gsp-tools==0.1.2
idf.py set-target esp32p4
idf.py build flash monitor
```

For S31, use `idf.py --preview set-target esp32s31` and `idf.py --preview build flash monitor`. The default S31 profile rotates display and touch by 180°. Disable `SHOAL_ROTATE_180` for an upright panel.

The optional [embedded artwork configuration](../sdkconfig.flash) includes a smaller freshwater collection and uses [its own partition table](../partitions-flash.csv).

### P4 KDP landscape (JD9365)

Place the 800 × 1280 panel on its side. The aquarium fits the 1280 × 800 display at 1.25× scale, with 25-pixel margins above and below. The port retains the landscape world in PSRAM and rotates changed regions into native panel coordinates. Touch uses the inverse mapping.

Start with a fresh KDP configuration. Replace `PORT` with the board's serial port. After flashing, close any serial monitor and install the full pack on the onboard eMMC. The KDP profile uses 4-bit SDR at 20 MHz.

```sh
idf.py -B build-kdp -D IDF_TARGET=esp32p4 -D SDKCONFIG="$PWD/build-kdp/sdkconfig" \
  -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.kdp' -p PORT build flash
python tools/sync_sdcard.py --port PORT
```

To use a microSD card instead, disable **ESP-Shoal → Use onboard eMMC for the aquarium pack** in the KDP configuration. Both media use `/sdcard/shoal`.

## Adapt another board

1. Implement panel setup in [shoal_display.c](../main/shoal_display.c). Pass the panel and buffer configuration to the GSP presenter. Supply native touch coordinates in [shoal_touch.c](../main/shoal_touch.c). Map native input to the aquarium using the same orientation as the display.
2. Mount storage in [shoal_sdcard.c](../main/shoal_sdcard.c). The [application](../main/app_main.c) opens the pack and selects which assets to cache in PSRAM.
3. For a new chip, extend [SUPPORTED_TARGETS](../CMakeLists.txt), select the drivers in the [component manifest](../main/idf_component.yml) and [build file](../main/CMakeLists.txt), and supply the target’s SDK defaults.

Run the shared regressions on the host before checking display, touch and storage on the device:

```sh
cmake -S tests -B build-host
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```
