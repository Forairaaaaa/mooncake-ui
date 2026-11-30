# M5Stack Tab5 (ESP32-P4) host

ESP-IDF host for M5Stack Tab5 (ESP32-P4, native `720×1280` MIPI-DSI portrait).

## Build and flash

Run the commands below from the repository root in an activated ESP-IDF environment, replacing `<PORT>` with your device's serial port:

```sh
idf.py -C examples/platforms/m5stack_tab5_esp32p4 \
  -B "$PWD/build/examples/m5stack_tab5_esp32p4" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_tab5_esp32p4/sdkconfig" \
  -DMCUI_EXAMPLE_APP=l1_benchmark build
idf.py -C examples/platforms/m5stack_tab5_esp32p4 \
  -B "$PWD/build/examples/m5stack_tab5_esp32p4" \
  -p <PORT> flash monitor
```

Pass `-DMCUI_EXAMPLE_APP=l3_settings` to build the touch settings demo, or `-DMCUI_EXAMPLE_APP=l1_confetti` for the confetti demo.
Pass `-DMCUI_EXAMPLE_APP=l1_thinking_orb` for the nine-state thinking orb.
Use `-DMCUI_EXAMPLE_APP=l3_meters` for five auto-cycling gauges with animated readings.

## Serial output

Open the serial monitor at `115200` baud to view display and touch initialization logs and periodic frame-rate and rendering telemetry.

## Notes

- **ESP32-P4 silicon revisions**: The default `sdkconfig.defaults` targets ESP-IDF 5.4 at 360 MHz for early P4 (`< v3.0`) silicon. On ESP-IDF 5.5+, pass a revision-specific defaults file alongside `sdkconfig.defaults` via `SDKCONFIG_DEFAULTS` in a clean build directory: set `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` and `CONFIG_ESP32P4_REV_MIN_0=y` for `< v3.0`, or select the `v3.x` silicon revision with `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_400=y` for `v3.x`.
- **Docker build**: To build with the repository's Docker toolchain instead of a local ESP-IDF install, run `idf.py` through `./tools/dev_shell.sh` (using `/workspace/build/examples/m5stack_tab5_esp32p4` for `-B` and `-DSDKCONFIG`) and flash from the host with `./tools/flash_host.sh --idf build/examples/m5stack_tab5_esp32p4 --port <PORT> --chip esp32p4`.
