# SDL2 desktop host

Desktop host using SDL2. Run the commands below from the repository root with an SDL2 development package available to CMake.

## Build and run

```sh
cmake -S examples/platforms/sdl -B build/examples/sdl -DMCUI_EXAMPLE_APP=l1_benchmark
cmake --build build/examples/sdl
./build/examples/sdl/mcui_example_sdl
```

To try the touch settings page, configure with `-DMCUI_EXAMPLE_APP=l3_settings`.
Configure with `-DMCUI_EXAMPLE_APP=l1_thinking_orb` for the nine-state thinking orb.
Use `-DMCUI_EXAMPLE_APP=l3_meters` for five auto-cycling gauges with animated readings.
Click to open a page, drag the list to scroll, and drag sliders to change their
values. To try the round layout, run with `--width 468 --height 466 --round`.

## Options

- `--width W --height H` — override the default `320×240` logical screen size.
- `--round` — use an elliptical display mask fitted to the chosen size.
- Close the window or press `Esc` to quit.
