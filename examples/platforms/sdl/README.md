# SDL2 desktop host

Desktop host using SDL2. Run the commands below from the repository root with an SDL2 development package available to CMake.

## Build and run

```sh
cmake -S examples/platforms/sdl -B build/examples/sdl -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/sdl
./build/examples/sdl/mcui_example_sdl
```

## Options

- `--width W --height H` — override the default `320×240` logical screen size.
- Close the window or press `Esc` to quit.
