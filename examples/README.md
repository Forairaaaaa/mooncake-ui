# Mooncake UI examples

Examples follow a decoupled `apps/` × `platforms/` layout:

- `apps/` — platform-independent examples (no platform or bus code).
- `platforms/` — independently buildable hosts. Each platform declares the apps it supports, selects one with `-DMCUI_EXAMPLE_APP=<name>` (defaulting to `l1_hello_world`), and documents its own build/run steps in its `README.md`.
- `common/example_app.h` — host/app handshake (`Init`, `Update`, `Render`, `OnInput`, `NeedsRedraw`, `Shutdown`).

## Apps

| App | Layer | Notes |
| :--- | :--- | :--- |
| `l1_hello_world` | L1 (`mcui::render`) | Automatic drawing showcase; no input required |

## Platforms

| Platform | Target | Guide |
| :--- | :--- | :--- |
| `sdl` | Desktop (SDL2) | [`platforms/sdl/README.md`](platforms/sdl/README.md) |
| `wasm` | Browser (Emscripten) & native smoke | [`platforms/wasm/README.md`](platforms/wasm/README.md) |
| `m5stack_stopwatch_c152` | M5Stack StopWatch C152 (ESP32-S3, CO5300 468×466) | [`platforms/m5stack_stopwatch_c152/README.md`](platforms/m5stack_stopwatch_c152/README.md) |
| `m5stack_tab5_esp32p4` | M5Stack Tab5 (ESP32-P4, MIPI-DSI 1280×720 landscape) | [`platforms/m5stack_tab5_esp32p4/README.md`](platforms/m5stack_tab5_esp32p4/README.md) |

## Add an app or platform

- **App** — Create `apps/<name>/`, implement `IExampleApp`, and define `GetExampleApp()` in the `mcui_example_<name>` target. Add `<name>` to the supported-app list in each compatible platform's CMake configuration.
- **Platform** — Create an independent project under `platforms/<name>/` with its own `README.md`. Declare which apps it supports, compile or link the selected app, drive its lifecycle from the host loop, and forward any supported input through `OnInput`.
