# SDL2 desktop host

Desktop host using SDL2. Run the commands below from the repository root with an SDL2 development package available to CMake.

## Build and run

```sh
cmake -S examples/platforms/sdl -B build/examples/sdl -DMCUI_EXAMPLE_APP=l1_benchmark
cmake --build build/examples/sdl
./build/examples/sdl/mcui_example_sdl
```

Set `-DMCUI_EXAMPLE_APP=<name>` to select an [app](../../README.md#apps).

- `l3_settings` supports a round layout with `--width 468 --height 466 --round`.
- `l1_cover_flow` shows the Click Wheel in portrait mode (`--width 420 --height 720`).
- In `l1_m3_chat`, click the theme pill or press Left/Right to switch themes. Drag to scroll.

## Options

- `--width W --height H` — override the default `320×240` logical screen size.
- `--round` — use an elliptical display mask fitted to the chosen size.
- Close the window to quit. `Esc` goes back in Cover Flow and quits other apps.

### Music capsule

Configure with `-DMCUI_EXAMPLE_APP=l1_dynamic_island`. Set
`-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` to bake procedural album art and use local fonts.
Press and hold the capsule to expand; drag up or click outside to collapse; swipe horizontally on the compact capsule to toggle Idle; click the bottom-right button to toggle Light/Dark mode. Up/Down change state, Left/Right skip tracks, and Space/Enter toggles playback.
