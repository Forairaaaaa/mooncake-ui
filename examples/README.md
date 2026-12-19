# Mooncake UI examples

Examples follow a decoupled `apps/` × `platforms/` layout:

- `apps/` — platform-independent example apps with no board or bus code.
- `platforms/` — independently buildable platform hosts. Choose an app with `-DMCUI_EXAMPLE_APP=<name>`. The default is `l1_benchmark` except on WASM, where `all` bundles every app and the workbench opens Cover Flow first.
- `common/example_app.h` — host/app interface (`Init`, `Resize`, `Update`, `Render`, `OnInput`, `OnFrameComplete`, `NeedsRedraw`, `Shutdown`).

## Apps

| App | Layer | Description |
| :--- | :--- | :--- |
| `l1_benchmark` | L1 (`mcui::render`) | 15 deterministic rasterization and dirty-region benchmarks with a timing and coverage report |
| `l1_cover_flow` | L1 rendering with L2 input and motion | Perspective album sleeves, fading reflections, and a reversible flip to a tracklist (plus portrait Click Wheel mode on tall displays). Runs on `headless`, `sdl`, `sdl_gles`, `linux_drm_gles`, `wasm`, and `m5stack_tab5_esp32p4`. |
| `l1_app_opening` | L1 mesh with L2 springs | Tap an icon to expand it into a full-screen card. Reverse mid-flight or tap another visible icon to switch. [Web only](platforms/wasm/README.md#app-opening). |
| `l1_m3_chat` | L1 rendering with L2 input and motion | Material 3 Expressive three-speaker chat showcase with spring-morphed grouped bubbles/tails, inertial scrolling, and live floating theme switching. Runs on `headless`, `sdl`, `sdl_gles`, `wasm`, and `m5stack_tab5_esp32p4`. |
| `l1_dynamic_island` | L1 rendering with L2 input | Music capsule with spring transitions, album-tinted waveform, and playback controls. Runs on `headless`, `sdl`, `sdl_gles`, `wasm`, and `m5stack_tab5_esp32p4`. |
| `l1_confetti` | L1 (`mcui::render`) | Falling confetti with tumbling paper pieces (inspired by [canvas-confetti](https://github.com/catdad/canvas-confetti)); no input required |
| `l1_thinking_orb` | L1 (`mcui::render`) | Cycling dotted orb animations (inspired by [thinking-orbs](https://github.com/Jakubantalik/thinking-orbs)); no input required |
| `l3_settings` | L2 + L3 (`mcui::core`, `mcui::kit`) | Touch settings with inertial scrolling, sliders, themes, and a reset dialog on rectangular and round displays |
| `l3_meters` | L3 (`mcui::kit`) | Five auto-cycling gauges with spring motion and rolling `NumberFlow` readings |

## Assets

`-DMCUI_EXAMPLE_FETCH_ASSETS=OFF` skips asset downloads. All apps except
`l1_benchmark`, `l1_confetti` and `l1_app_opening` use Python 3. Offline, `l1_m3_chat` and
`l1_dynamic_island` still need Pillow and suitable fonts (e.g. DejaVu Sans
Regular and Bold). The other apps have built-in or generated fallbacks.

Cover Flow requires Effects and Vector. See the [Tab5 build](platforms/m5stack_tab5_esp32p4/README.md#portrait-cover-flow).

## Platforms

| Platform | Target | Guide |
| :--- | :--- | :--- |
| `sdl` | Desktop (SDL2) | [`platforms/sdl/README.md`](platforms/sdl/README.md) |
| `sdl_gles` | Desktop GPU (SDL2 with OpenGL 3.3 Core or OpenGL ES 3.0) | [SDL GLES guide](platforms/sdl_gles/README.md) |
| `linux_drm_gles` | Embedded Linux GPU (DRM/KMS, GBM, EGL and evdev) | [Linux DRM GLES guide](platforms/linux_drm_gles/README.md) |
| `linux_drm` | Embedded Linux (DRM/KMS and evdev) | [`platforms/linux_drm/README.md`](platforms/linux_drm/README.md) |
| `headless` | Native CLI (default app: `l1_benchmark`) | [`platforms/headless/README.md`](platforms/headless/README.md) |
| `wasm` | Browser (WebAssembly / Emscripten) | [`platforms/wasm/README.md`](platforms/wasm/README.md) |
| `m5stack_stopwatch_c152` | M5Stack StopWatch C152 (ESP32-S3, 468×466 round AMOLED) | [`platforms/m5stack_stopwatch_c152/README.md`](platforms/m5stack_stopwatch_c152/README.md) |
| `m5stack_tab5_esp32p4` | M5Stack Tab5 (ESP32-P4, 720×1280 MIPI-DSI portrait) | [`platforms/m5stack_tab5_esp32p4/README.md`](platforms/m5stack_tab5_esp32p4/README.md) |

## Adding an app or platform

- **App** — Create `apps/<name>/`, implement `IExampleApp`, and expose `GetExampleApp()` from the `mcui_example_<name>` target. Add `<name>` to the supported-app list in each compatible platform's `CMakeLists.txt`.
- **Platform** — Create an independent project under `platforms/<name>/` with its own `README.md`. Declare the apps it supports, build or link the selected app, drive its lifecycle from the host loop, and forward any available input through `OnInput`.
