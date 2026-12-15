# Headless host

Run examples and L1 benchmarks from a terminal. The host requires CMake and a
C++20 compiler. Run the commands from the repository root.

## Build

```sh
cmake -S examples/platforms/headless -B build/examples/headless
cmake --build build/examples/headless --config Release
```

Set `-DMCUI_EXAMPLE_APP=<name>` to select an [app](../../README.md#apps) (default `l1_benchmark`).
Single-configuration generators default to `Release`.

## Run example app

```sh
./build/examples/headless/mcui_example_headless --verify-pixels
```

Pixel verification compares each recorded frame with a full redraw and returns
an error if any pixels differ. The comparison and reference redraw are excluded
from the reported frame time.

To capture settings on a round screen after building with `l3_settings`:

```sh
./build/examples/headless/mcui_example_headless --width 468 --height 466 --round \
  --swapped --strip-rows 16 --frames 30 --verify-pixels --save-png /tmp/l3_settings_round.png
```

To capture Cover Flow in strip mode after building with `l1_cover_flow`:

```sh
./build/examples/headless/mcui_example_headless --width 480 --height 320 \
  --strip-rows 16 --frames 180 --verify-pixels --save-png /tmp/cover_flow.png \
  --save-dirty-png /tmp/cover_flow_dirty.png --json /tmp/cover_flow.json
```

## Run L1 microbenchmark

```sh
./build/examples/headless/mcui_l1_microbench --json build/examples/headless/microbench.json
```

The table reports recording, swapping, and dirty-region timings for lists from
16 to 1,024 commands. Each timing is in nanoseconds per operation, with an
additional per-command median.

## Options

- `--width W` and `--height H` set the example size. The default is `320×240`,
  and each dimension is clamped to `[64, 1920]`.
- `--frames N` sets the number of example update ticks. The default is `670`.
- `--round` masks the display to an ellipse fitted to the chosen dimensions.
- `--swapped` selects byte-swapped RGB565. The default is native RGB565.
- `--strip-rows N` renders with two N-row strip buffers. Use an integer from 1
  through the final height. Omitting the option uses a direct framebuffer.
- `--verify-pixels` enables the full redraw comparison in either mode and byte order.
- `--save-png PATH` saves the final example frame as a PNG.
- `--save-dirty-png PATH` saves the final frame with the last rendered frame’s
  presentation regions outlined in red.
- `--json PATH` saves the example summary or microbenchmark results.

The example summary includes `format` (`rgb565` or `rgb565_swapped`), `mode`
(`direct` or `strip`), `strip_rows` (0 in direct mode), `total_dirty_pixels`,
`total_replayed_pixels`, and `round` (`true` when `--round` is enabled and
`false` otherwise). The two totals sum the compositor's per-frame work over
the run.

### Music capsule

Configure with `-DMCUI_EXAMPLE_APP=l1_dynamic_island`. Set
`-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to bake procedural album art and use local fonts.
Capture Idle, Compact, Expanded, or the second track with `--frames 20`, `90`, `180`, or `360`. Use `--strip-rows 16 --verify-pixels` at `480×320` or `720×1280`.
