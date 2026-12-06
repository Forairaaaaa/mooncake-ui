# M5Stack Tab5 (ESP32-P4) host

ESP-IDF host for M5Stack Tab5 (ESP32-P4, native `720×1280` MIPI-DSI portrait, default backlight `200/255`).

## Rendering pipeline

The Tab5 host drives `Compositor` in `RenderMode::kPartialStrip` using:

- **Dual internal HP SRAM ping-pong strips**: allocates two 128-byte-aligned DMA strips in internal SRAM (up to `720×64` each, automatically stepping down to `48`/`32`/`16` rows or PSRAM fallback if internal RAM is constrained), eliminating the 1.84 MB PSRAM logical framebuffer.
- **Non-blocking PPA SRM submission**: uses `PPA_TRANS_MODE_NON_BLOCKING` (`PPA_DATA_BURST_LENGTH_64`, `align_x = 16`, `align_y = 1` at `rotation = 0` or `16` when rotated) to transfer finished strips into the MIPI-DSI scanout buffer while the CPU renders the next strip.
- **Dual-core rasterization (`tab5_dual_core.h`)**: pairs `CPU0` with a pinned `CPU1` worker task (`Tab5DualCoreRasterizer`) sharing ESP32-P4's coherent L1 data cache, splitting `kBlitMesh` quads along cache-line-aligned X columns and large fills/blits along Y rows with a short spin-then-sleep wakeup to keep `IDLE1` watchdog-safe.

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

### Material 3 Expressive chat

Build with `-DMCUI_EXAMPLE_APP=l1_m3_chat` and the stock `sdkconfig.defaults`. This demo
uses the native `720×1280` portrait panel with touch enabled and requires only base L1 and
L2. Tap to advance the conversation, tap the top floating theme pill to switch Material 3
Expressive color schemes live, or drag vertically to revisit earlier messages. The
asset baker uses Pillow. Add `-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to bake installed fonts
without network access.

### Portrait Cover Flow

The Cover Flow demo uses the native `720×1280` panel at rotation `0` with capacitive touch,
a flat Silver panel, and an interactive Click Wheel. Build it with the effects and vector
defaults overlay in a separate build directory so ESP-IDF starts with a fresh `sdkconfig`.

```sh
idf.py -C examples/platforms/m5stack_tab5_esp32p4 \
  -B "$PWD/build/examples/m5stack_tab5_cover_flow" \
  -DSDKCONFIG="$PWD/build/examples/m5stack_tab5_cover_flow/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.cover_flow" \
  -DMCUI_EXAMPLE_APP=l1_cover_flow -DMCUI_EXAMPLE_FETCH_ASSETS=OFF build
```

The Tab5 Cover Flow host enables `MCUI_COVER_FLOW_SHELF_CACHE`. It caches lit side sleeves with
their reflections, settled flip wings, and the flat tracklist card in RGB565. Moving meshes use
nearest sampling and return to bilinear sampling at rest. Side reflections remain visible through
scrolling and flips. Pass `-DMCUI_COVER_FLOW_SHELF_CACHE=OFF` to benchmark the live bilinear
renderer, which is the default for desktop, headless, and GPU hosts.

## Serial output

Open the serial monitor at `115200` baud to view display and touch initialization logs and periodic frame-rate and rendering telemetry.

## Notes

- **ESP32-P4 silicon revisions**: The default `sdkconfig.defaults` targets ESP-IDF 5.4 at 360 MHz for early P4 (`< v3.0`) silicon. On ESP-IDF 5.5+, pass a revision-specific defaults file alongside `sdkconfig.defaults` via `SDKCONFIG_DEFAULTS` in a clean build directory: set `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` and `CONFIG_ESP32P4_REV_MIN_0=y` for `< v3.0`, or select the `v3.x` silicon revision with `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_400=y` for `v3.x`.
- **Docker build**: To build with the repository's Docker toolchain instead of a local ESP-IDF install, run `idf.py` through `./tools/dev_shell.sh` (using `/workspace/build/examples/m5stack_tab5_esp32p4` for `-B` and `-DSDKCONFIG`) and flash from the host with `./tools/flash_host.sh --idf build/examples/m5stack_tab5_esp32p4 --port <PORT> --chip esp32p4`.

### Music capsule

Configure with `-DMCUI_EXAMPLE_APP=l1_dynamic_island`. Set
`-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to bake procedural album art and use local fonts.
Use the stock `sdkconfig.defaults`. Touch is enabled for touch-and-hold expand, upward drag or outside tap collapse, horizontal Compact/Idle swipe, scrubbing, playback controls, and Light/Dark theme switching.
