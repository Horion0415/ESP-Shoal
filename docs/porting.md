# Porting ESP-Shoal

Studio and the firmware use the same [simulation and renderer](../components/shoal_core/). The aquarium draws a 1024 × 600 RGB565 canvas.

## Build a reference port

From the repository root, activate ESP-IDF 6.1 and run `python -m pip install esp-gsp-tools==0.1.2` in its Python environment. Choose your target and replace `PORT` with its serial port.

**ESP32-P4**

```sh
idf.py set-target esp32p4
idf.py -p PORT flash
```

**ESP32-S31**

```sh
idf.py --preview set-target esp32s31
idf.py --preview -p PORT flash
```

Load the [aquarium pack](../README.md#load-fish-and-habitats) for the full collection. To embed the smaller freshwater collection, add `-DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.flash"` to the `set-target` command before the action name.

## Adapt another board

- Configure the panel and framebuffer in [shoal_display.c](../main/shoal_display.c). Supply touch input in [shoal_touch.c](../main/shoal_touch.c) so it maps to the displayed canvas.
- Mount storage in [shoal_sdcard.c](../main/shoal_sdcard.c). The application expects the pack index at `/sdcard/shoal/pack.bin`.
- For another chip, update [SUPPORTED_TARGETS](../CMakeLists.txt), select its [driver dependencies](../main/idf_component.yml) and supply target configuration defaults.

Run the shared tests from the repository root.

```sh
cmake -S tests -B build-host
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```
