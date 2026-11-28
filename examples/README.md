# Mooncake UI examples

- `apps/` contains platform-independent examples such as `l1_hello_world`, an automatic L1
  drawing demo that uses `mcui::render` and requires no input.
- `platforms/` contains independently buildable hosts. Each declares the apps it supports and
  selects one with `-DMCUI_EXAMPLE_APP=<name>`. Both hosts default to `l1_hello_world`.
- `common/example_app.h` is the handshake. The host owns the display and frame loop and gives
  the selected app its display capabilities, a canvas, and normalized input events.

Run the commands below from the repository root.

## SDL2 desktop

Use an installed SDL2 development package available to CMake.

```sh
cmake -S examples/platforms/sdl -B build/examples/sdl -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/sdl
./build/examples/sdl/mcui_example_sdl
```

The logical screen defaults to 320×240. Use `--width W --height H` to override it. Close the
window or press Esc to quit. Use `--frames N` for a bounded run.

## WASM browser

With the repository's Emscripten SDK already installed, activate it in your shell and build the
standalone host.

```sh
source .tools/emsdk/emsdk_env.sh
emcmake cmake -S examples/platforms/wasm -B build/examples/wasm -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/wasm
python3 -m http.server --directory build/examples/wasm 8000
```

Open [the example page](http://localhost:8000/) to view the simulated screen.

For a native smoke run without Emscripten, use a separate build directory.

```sh
cmake -S examples/platforms/wasm -B build/examples/wasm-smoke -DMCUI_EXAMPLE_APP=l1_hello_world
cmake --build build/examples/wasm-smoke
./build/examples/wasm-smoke/mcui_wasm_smoke
```

## Add an app or platform

- **App** — Create `apps/<name>/`, implement `IExampleApp`, and define `GetExampleApp()` in the
  `mcui_example_<name>` target. Add `<name>` to the supported-app list in each compatible
  platform's CMake configuration.
- **Platform** — Create an independent project under `platforms/<name>/`. Declare which apps it
  supports, link the selected app target, and call its `Init`, `Update`, `Render`, and `Shutdown`
  methods from the host loop. Forward any supported input through `OnInput`.
