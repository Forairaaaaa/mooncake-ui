# Requirement Decomposition, Layering, Host Architecture & Libraries

This reference explains how to map product features across MooncakeUI's three layers, structure host application code (state machine, MVP, MVVM), and choose compatible third-party libraries.

## 1. Decomposing Requirements Across Layers

Do not force an entire product into one layer. Mix layers across screens — and even within the same screen via `CustomCanvas` / `CustomInteractive` — so every region pays only for what it uses.

| Feature / Region Category | Best Layer | Rationale |
| :--- | :--- | :--- |
| Live oscilloscopes, audio spectrums, analog gauges, camera HUDs, animated robot faces/mascots, boot logos | **L1 (`mcui::render`)** | Full control over `DrawId` granularity, offscreen baking, transforms, and zero widget overhead. |
| Bespoke launchers, rotary menus, media players, portable instruments with gesture/encoder navigation | **L2 + L1** | Reuses `GestureRecognizer`, `FocusManager`, `LayerStack`, `SpringState`, `ScrollState`, and `SnapshotTransition` while keeping custom visuals. |
| Simple fixed-size settings screens, Wi-Fi/BLE lists, alarm/schedule lists, confirmation modals | **L3 (`mcui::kit`)** | Single-pass `PageBuilder`, `ScrollView` (with optional `immediate_focus_reveal`), `Roller`, `NumberFlow`, and `StyleHooks`. |
| Simple L3 page with one high-FPS plot, live gauge, or custom interactive control | **L3 + `CustomCanvas` / `CustomInteractive`** | Preserves declarative layout and focus navigation while giving the hot region a clipped, z-layered L1/L2 sandbox. |

### Anti-Patterns to Avoid

- **Prematurely dropping L3 to L1 for speed**: Layout and widget recording in L3 is typically a tiny fraction of frame time compared to bus transfers and pixel rasterization. Always profile the display backend and raster hotspots before rewriting L3 views in L1.
- **Leaking bespoke widget state into L2**: Keep L2 purely headless and visual-free. Store custom interactive widget state in app models, `CustomInteractive`, or L3 `KitStateStore`.
- **Reusing the same logical `WidgetId` on an L3 container and its child**: Giving a `Card` or `ScrollView` the same `WidgetId` as an inner `Switch`/`Slider`/`Button` causes silent hit-registry, state-slot, or display-list collisions (appearing as missing or unresponsive widgets). Scope nested containers with `PushId(...)` or distinct `CombineId(...)` keys.
- **Putting all screens into one giant `DisplayList`**: Size `DisplayList` and `HitRegistry` for the active screen (plus active modal layers), not the sum of every screen in the product.

## 2. Host Application Architectures (State Machine / MVP / MVVM)

MooncakeUI does not dictate your app loop, routing, or state management.

### Standard Decoupled Frame Loop

```text
[Background Tasks: Touch / Encoder / Buttons / IMU / Network / DSP]
        |  atomic snapshots or lock-free event queue
        v
[UI Task / Main Loop]
  1. Drain latest input events -> GestureRecognizer / FocusManager / LayerStack
  2. Apply domain logic (State Machine / Presenter / ViewModel)
  3. Step animations: UiStateStore::StepAll(dt_ms), SnapshotTransition::Step(dt_ms)
  4. Record frame: DisplayList::Clear() -> Canvas / PageBuilder
  5. Submit: Compositor::RenderFrame(list)
  6. Reset FrameArena
  7. Wait for input, a model change or the next scheduled update when all motion settles
```

### Choosing a Host Pattern

- **State Machine / Screen Controller**: Ideal for desktop robots, instruments, audio gear, and wearables with discrete modes. Each screen owns its state struct and exposes `OnInput(...)`, `Update(dt_ms)`, and `Render(Canvas& / PageContext&)`.
- **MVP (Model-View-Presenter)**: Ideal for multi-page instruments, handheld controllers, or testable desktop-simulated UIs.
  - **View** is a pure render function taking `const ViewModel&` and returning user intents (clicked IDs, changed values).
  - **Presenter** translates intents into hardware/service calls and updates state.
- **MVVM (Model-View-ViewModel)**: Ideal for reactive settings panels and smart-home controls.
  - **ViewModel** holds zero-heap `mcui::core::Observable<T>` properties.
  - **View** binds controls directly via `Binding<T>::FromObservable(vm.target_temp)` and attaches `ObserverNode` only for side effects.

### Keep slow work outside frame recording

Use the host's existing event loop, tasks or DMA to keep blocking peripheral, network and
storage operations off the render path. Coalesce sensor values when only the latest sample
matters. Preserve pointer transitions and their timestamps. Choose task affinity and queue
limits from measured latency and the board's scheduling constraints.

### Input, state and frame lifetime

- Preserve gesture order during slow frames. Process pending samples before submitting the
  latest scene. One frame can issue several `Present()` calls for different rectangles or strips.
- For L3, hit-test against the previous registry. Clear the next registry once before rebuilding
  the page and its overlays. Swap registries after the complete build.
- Read `PageBuilder::Diagnostics()` before leaving builder scope. On a tight task stack, keep
  large buffers in host-owned storage and measure peak stack use on the target.
- Before sleeping, check both state stores when present, transitions, app motion, timers,
  model changes and pending invalidations. Schedule long-press ticks even while a held pointer
  is stationary. Submit the final settled pose.
- If a press only wakes the display, consume the corresponding release too.

### Sharing views between firmware and simulation

Keep view code, state and assets shared. The firmware host owns panel setup, I/O and timing.
A desktop test can call the same view with recorded inputs and a `HeadlessBackend`.

In a CMake subproject both simulator backends default off. Set the needed options **before**
`add_subdirectory`. This example assumes a render-only test with a local library checkout.
Adapt the path and sources to the consuming project.

```cmake
cmake_minimum_required(VERSION 3.21)
project(ui_check LANGUAGES CXX)
set(MCUI_ENABLE_CORE OFF)
set(MCUI_BUILD_HEADLESS ON)
add_subdirectory(vendor/mooncake-ui mooncake-ui EXCLUDE_FROM_ALL)
add_executable(ui_check main.cc)
target_link_libraries(ui_check PRIVATE mcui::render mcui_headless)
```

The backend target exports `#include "headless_backend.h"`. For a shared view library,
link it publicly to the highest layer it uses and link the host to the view and backend.
Keep core enabled for `mcui::core` and both layers enabled for `mcui::kit`. For a browser
host set `MCUI_BUILD_WASM` and link `mcui_wasm`. See [simulation checks](simulator-and-hil-testing.md).

## 3. Third-Party Libraries & License Hygiene

MooncakeUI is **MIT License** and bundles only permissive kernels (`stb_truetype` MIT/PD, `PNGdec` Apache-2.0+Zlib, `JPEGDEC` Apache-2.0, `AnimatedGIF` Apache-2.0).

### Recommended Companion Ecosystem

| Domain | Recommended Choices | Guidance |
| :--- | :--- | :--- |
| Display & bus drivers | **LovyanGFX / M5GFX** (MIT), **ESP-IDF `esp_lcd`** (Apache-2.0), vendor HALs | Keep all hardware bus code in host HAL behind `IDisplayBackend`. |
| Typography | **Google Fonts (SIL OFL 1.1)** baked via `tools/asset_baker/bake_font.py` (in the `mooncake-ui` repository) | Prefer 4-bit `BitmapFont` for predictable Flash/RAM and fast rendering; enable `MCUI_RENDER_TTF` when dynamic font sizes or large glyph sets (e.g. CJK) are needed. |
| Iconography | **Tabler Icons** / **Lucide** (MIT / ISC) baked via `tools/asset_baker/bake_icon.py` (in the `mooncake-ui` repository) | Bake uniform-weight 4-bit `AlphaMaskAsset` icons; tint dynamically via `Color`. |
| Static color bitmaps | PNG / PAM / PPM baked via `tools/asset_baker/bake_image.py` (stdlib-only, in `mooncake-ui`) | Bake offline `SurfaceView` headers directly in `kRgb565`, `kRgb565Swapped` (matching SPI/QSPI bus byte order), or premultiplied `kArgb8888`. |
| Image / animation decoding | Built-in `MCUI_RENDER_CODEC_QOI` / `PNG` / `JPEG` / `GIF` | Enable only the formats you actually decode. Use `QOI` for lossless compressed built-in assets. If user-uploaded legacy files require Adam7 interlaced or 16-bit PNG, keep a permissive fallback decoder (e.g. LodePNG, Zlib) in the host app on `kUnsupportedFormat`. |
| Config / IPC / DSP | **ArduinoJson** (MIT), **nanopb** (Zlib), **esp-dsp** (Apache-2.0), **kissfft** (BSD-3) | Run parsing and DSP off the render loop; hand ready-to-draw arrays to L1/L3. |

### License Red Line

MooncakeUI requires permissive licenses for library code, backends and bundled dependencies. Keep external development tools separate. Check host dependencies and asset redistribution terms against the application’s own requirements.
