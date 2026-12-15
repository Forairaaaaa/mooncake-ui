# M5Stack Tab5 (ESP32-P4) host

ESP-IDF 5.4+, M5GFX, 720×1280 portrait MIPI-DSI. Supports all [example apps](../../README.md#apps).

## Build

Run from the repository root. The [defaults](sdkconfig.defaults) request 360 MHz.
Use a fresh build directory when changing P4 revisions. For early silicon
(< v3.0) on ESP-IDF 5.5, set the following overlay before building.

```sh
mkdir -p build/examples
printf '%s\n' CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y CONFIG_ESP32P4_REV_MIN_0=y \
  > build/examples/tab5-early.defaults
revision_defaults="$PWD/build/examples/tab5-early.defaults"
```

For v3.x, set `revision_defaults` to a matching revision and clock overlay.
Leave it unset to use the project defaults alone.

```sh
project=examples/platforms/m5stack_tab5_esp32p4
out="$PWD/build/examples/m5stack_tab5_esp32p4"
idf.py -C "$project" -B "$out" -DSDKCONFIG="$out/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults${revision_defaults:+;$revision_defaults}" \
  -DMCUI_EXAMPLE_APP=l1_benchmark build
```

Change `MCUI_EXAMPLE_APP` to select a demo. Touch is enabled for `l3_settings`,
`l1_m3_chat`, `l1_dynamic_island` and `l1_cover_flow`.

### Portrait Cover Flow

Use a separate build for the [Effects and Vector overlay](sdkconfig.defaults.cover_flow)
and [3 MiB app partition](partitions.cover_flow.csv).

```sh
project=examples/platforms/m5stack_tab5_esp32p4
out="$PWD/build/examples/m5stack_tab5_cover_flow"
idf.py -C "$project" -B "$out" -DSDKCONFIG="$out/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.cover_flow${revision_defaults:+;$revision_defaults}" \
  -DMCUI_EXAMPLE_APP=l1_cover_flow -DMCUI_EXAMPLE_FETCH_ASSETS=OFF build
```

Shelf caching defaults to on. Set `-DMCUI_COVER_FLOW_SHELF_CACHE=OFF` for live bilinear rendering.

## Flash

Set `PORT` and keep `project` and `out` from the selected build.

```sh
idf.py -C "$project" -B "$out" -DSDKCONFIG="$out/sdkconfig" \
  -p "${PORT:?Set PORT first}" flash monitor
```

For [host flashing](../../../docs/DEVELOPMENT.md#docker-and-host-flashing), use `--chip esp32p4`.

## Rendering

The [dual-core rasterizer](main/tab5_dual_core.h) draws into two RGB565 strips.
The [display backend](main/tab5_display.h) transfers them to one scanout buffer
using asynchronous PPA SRM or a CPU fallback. There is no VSYNC page flip.
The 115200-baud startup log reports strip size, memory placement and transfer mode.
