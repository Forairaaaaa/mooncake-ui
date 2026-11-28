# M5Stack Tab5 host

This ESP-IDF example runs `l1_hello_world` on the Tab5 at 1280×720 in landscape.
Mooncake UI draws to a 1,843,200-byte RGB565 surface in PSRAM. The display backend
rotates dirty rectangles with PPA or falls back to CPU rotation. M5GFX allocates two
DPI framebuffers (about 3.5 MiB total). The backend updates the first framebuffer
and leaves it selected for scanout.

## Build and flash

Run these commands from the repository root. Replace the serial port with the
port assigned to the Tab5.

```sh
DOCKER_CONTEXT=orbstack ./tools/dev_shell.sh idf.py -C examples/platforms/m5stack_tab5_esp32p4 \
  -B /workspace/build/examples/m5stack_tab5_esp32p4 \
  -DSDKCONFIG=/workspace/build/examples/m5stack_tab5_esp32p4/sdkconfig build
./tools/flash_host.sh --idf build/examples/m5stack_tab5_esp32p4 \
  --port /dev/cu.usbmodem101 --chip esp32p4
```

With an activated local ESP-IDF shell, use absolute build and `sdkconfig` paths.

```sh
idf.py -C examples/platforms/m5stack_tab5_esp32p4 \
  -B "$PWD/build/examples/m5stack_tab5_esp32p4" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_tab5_esp32p4/sdkconfig" build
```

`-DMCUI_EXAMPLE_APP=l1_hello_world` selects the supported app explicitly. The build
directory contains `sdkconfig` and `dependencies.lock`. ESP-IDF downloads M5GFX to
`managed_components/` next to this README. That directory can be removed after building.

## ESP32-P4 revisions

The Docker ESP-IDF 5.4 build uses 360 MHz and targets early P4 v0.x/v1.x silicon.
With ESP-IDF 5.5 or later, add a revision-specific SDK defaults file and use a
fresh build directory for each silicon family. For P4 `< v3.0`, set
`CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` and `CONFIG_ESP32P4_REV_MIN_0=y`. For P4
`v3.x`, use the SDK's v3.x revision selection and
`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_400=y`. Pass the platform defaults and your
revision defaults, in that order, as a semicolon-separated `SDKCONFIG_DEFAULTS` list.

## Serial telemetry

Open the serial console at 115200 baud. Each one-second report includes:

| Field | Meaning |
| --- | --- |
| `app` | Selected application |
| `fps` | Frames submitted per second |
| `render_us` | Mean time per frame for recording and compositing, in microseconds |
| `present_us` | Mean time per frame submitting dirty rectangles, in microseconds |
| `dirty_rects`, `dirty_px` | Mean compositor damage rectangles and pixels per frame |
| `free_psram` | Available PSRAM in bytes |
| `stack_hwm` | Minimum main-task stack space remaining, in bytes |
