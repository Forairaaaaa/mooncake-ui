# SDL2 desktop host

Run the commands below from the repository root. Requires an installed SDL2 development package available to CMake.

```sh
cmake -S examples/platforms/sdl -B build/examples/sdl -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/sdl
./build/examples/sdl/mcui_example_sdl
```

## Options

- `--width W --height H` — override the default `320×240` logical screen size.
- `--frames N` — run a bounded number of frames and exit.
- Close the window or press `Esc` to quit.
