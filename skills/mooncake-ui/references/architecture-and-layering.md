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
  7. If !HasActiveAnimations() and no pending input -> sleep / wait for event
```

### Choosing a Host Pattern

- **State Machine / Screen Controller**: Ideal for desktop robots, instruments, audio gear, and wearables with discrete modes. Each screen owns its state struct and exposes `OnInput(...)`, `Update(dt_ms)`, and `Render(Canvas& / PageContext&)`.
- **MVP (Model-View-Presenter)**: Ideal for multi-page instruments, handheld controllers, or testable desktop-simulated UIs.
  - **View** is a pure render function taking `const ViewModel&` and returning user intents (clicked IDs, changed values).
  - **Presenter** translates intents into hardware/service calls and updates state.
- **MVVM (Model-View-ViewModel)**: Ideal for reactive settings panels and smart-home controls.
  - **ViewModel** holds zero-heap `mcui::core::Observable<T>` properties.
  - **View** binds controls directly via `Binding<T>::FromObservable(vm.target_temp)` and attaches `ObserverNode` only for side effects.

### Mandatory Concurrency Boundary

**Never poll slow I2C/SPI peripherals, flash filesystems, or network sockets synchronously inside the UI render loop.** Offload touch controllers, encoders, IMUs, audio DSP, and storage I/O to dedicated tasks or DMA interrupts and pass timestamped atomic snapshots or bounded queues to the UI thread. On dual-core MCUs (e.g. ESP32-S3), pin the peripheral polling task to the **other** CPU core from the UI task, expire stale touch samples (e.g. older than ~50 ms), and keep a synchronous fallback only if task creation fails.

### Input Coalescing, Stack-Scope Hygiene, Idle-Skip & Screen-Off Wake Discipline

- **Coalesce input backlogs without dropping gesture paths**: When multiple pointer samples arrive during a slow frame, feed every queued sample in order into `GestureRecognizer` / `PageBuilder` logic (preserving intermediate points so drags are not lost), but compose and `Present()` **once** at the end of the batch rather than rendering stale intermediate frames.
- **Clear `next_hits` before every page rebuild**: Always call `next_hits.Clear()` before recording a frame (especially inside scrolled lists or modal menus) so stale pre-scroll hit regions cannot continue receiving taps.
- **End `PageBuilder` scope before `Compositor::RenderFrame()`**: On MCUs with tight FreeRTOS task stacks (8–10 KiB), wrap `PageBuilder` recording in an inner `{ ... }` block so its stack frame is reclaimed before `Compositor::RenderFrame()` / `DirtyTracker::Compute()` runs. If you enable opt-in duplicate-ID diagnostics (`PageContext::seen_id_buffer`), keep that buffer in static/member storage (reusable across sequential builders) rather than on the UI task stack.
- **Skip idle frame building**: When no input arrived, no model snapshot changed, and `!HasActiveAnimations()`, skip `DisplayList` recording and `RenderFrame()` altogether.
- **Guard screen-off wake gestures**: During sleep/screen-off states, halt UI presents and cut backlight/amp power while keeping touch/key polling active; consume the **entire** first wake gesture inside the protection state machine so releasing a wake tap never clicks an underlying control.

### Single-Source Multi-Target Layout (Firmware + Headless + WASM)

Keep all platform-independent UI views, state machines, and assets in one shared directory (e.g. `main/ui/`) compiled identically across MCU firmware and host simulators:

- **MCU firmware**: Integrate `mooncake-ui` as an ESP-IDF component (`idf_component.yml` / `components/mooncake-ui`) or PlatformIO library, keeping board HAL, DMA/DSI buffers, and audio/I2C drivers outside the shared UI library.
- **Host Headless & WASM simulator (`simu/CMakeLists.txt`)**: Pull in `mooncake-ui` via `add_subdirectory(<path-to-mooncake-ui> mooncake-ui EXCLUDE_FROM_ALL)` and link the shared UI static library against `mcui::kit` (or `mcui::core` / `mcui::render`) plus `mcui_headless` (native CTest) or `mcui_wasm` (Emscripten).
- **Subproject CMake gotchas**: When `mooncake-ui` is included as a subproject (`PROJECT_IS_TOP_LEVEL` is `FALSE`), `MCUI_BUILD_HEADLESS` and `MCUI_BUILD_WASM` default to `OFF`—explicitly `set(MCUI_BUILD_HEADLESS ON)` for native builds or `set(MCUI_BUILD_WASM ON)` under `if(EMSCRIPTEN)`, enable only the needed `MCUI_RENDER_*` flags, and preload large runtime TTF assets in WASM via `"SHELL:--preload-file <font>@/<name>.ttf"`.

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

Never statically link GPL, LGPL, or AGPL libraries into MIT-licensed firmware or MooncakeUI extensions. External host CLI tools (`esptool`, `idf.py`, `pio`, `docker`) run as separate processes and do not affect target firmware licensing.
