# Headless host

Run examples and L1 benchmarks from a terminal. The host requires CMake and a
C++20 compiler. Run the commands from the repository root.

## Build

```sh
cmake -S examples/platforms/headless -B build/examples/headless
cmake --build build/examples/headless --config Release
```

`MCUI_EXAMPLE_APP` defaults to `l1_benchmark`. To build the animated primitives
demo, add `-DMCUI_EXAMPLE_APP=l1_hello_world` to the configure command.
Single-configuration generators default to `Release`.

## Run example app

```sh
./build/examples/headless/mcui_example_headless --verify-pixels
```

Pixel verification compares each recorded frame with a full redraw and returns
an error if any pixels differ. The comparison and reference redraw are excluded
from the reported frame time.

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
- `--verify-pixels` enables the full redraw comparison.
- `--save-png PATH` saves the final example frame as a PNG.
- `--json PATH` saves the example summary or microbenchmark results.
