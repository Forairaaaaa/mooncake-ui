# Proposal: Portrait iPod Classic Cover Flow Mode & M5Stack Tab5 (ESP32-P4) Host Integration

## Why

M5Stack Tab5 (ESP32-P4) ships with a native `720×1280` portrait MIPI-DSI display where `rotation = 0` avoids the 90° PPA SRM bandwidth bottleneck and cuts full-frame submission time roughly in half. Running `l1_cover_flow` in a portrait iPod Classic simulator layout—placing the 4:3 Cover Flow LCD screen in the upper half and an interactive Click Wheel in the lower half over a flat matte panel background—fits Tab5's native portrait ergonomics naturally while keeping per-frame dirty updates confined to the ~32% LCD viewport so ESP32-P4 maintains smooth interactive frame rates.

## What Changes

1. **Portrait iPod Classic Mode in `examples/apps/l1_cover_flow/`**:
   - Preserve the full-screen Cover Flow layout and appearance in landscape viewports (`width >= height`, e.g., `480×320`). Share the rendering optimizations with portrait mode and retain bit-exact strip-to-full-frame parity in both orientations.
   - When `height > width` (e.g., Tab5 `720×1280` or desktop `450×800`), automatically render a classic Silver iPod Classic layout inspired by `tvillarete/ipod-classic-js`:
     - Flat solid matte panel background (`#dcdcdc`) spanning the entire display by default for physical-bezel embedded devices (such as Tab5), with an optional `MCUI_COVER_FLOW_SHELL_CHROME` mode (enabled by default on desktop window hosts `sdl` / `sdl_gles`, disabled on Tab5 and `headless` by default) that adds simulated iPod Classic rounded outer chassis corners, subtle vertical Silver metallic shell gradient, and inner edge shading over a clean backdrop for richer desktop showcase presentation.
     - Upper 4:3 framed LCD viewport with a crisp black bezel border hosting the live Cover Flow 3D carousel, tracklist flip card, and status bar (with live Play/Pause icon toggling).
     - Lower centered interactive Click Wheel (`click_wheel.h` / `click_wheel.cc`) baked into a cached `OwnedSurface` (zero dirty pixels when idle) with `MENU`, `▶▶|`, `▶‖`, `|◀◀` indicators, a tactile center Select button, visual press feedback, angular ring-scroll gesture detection with one step per 24-degree detent and direct braking, and tap handling for all 5 wheel controls.
2. **M5Stack Tab5 (ESP32-P4) Host Integration (`examples/platforms/m5stack_tab5_esp32p4/`)**:
   - Add `l1_cover_flow` to `MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS` and `asset_apps`, enabling capacitive touch (`MCUI_TAB5_TOUCH=1`), `FrameArena`, and optional `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_VECTOR` scratch wiring while keeping native portrait (`rotation = 0`).
   - Provide an `sdkconfig.defaults.cover_flow` (or clear build recipe in `README.md`) enabling `CONFIG_MCUI_RENDER_EFFECTS=y` and `CONFIG_MCUI_RENDER_VECTOR=y` so `l1_cover_flow` compiles cleanly under ESP-IDF for ESP32-P4.
3. **L1 `DrawMeshTriangle` Hot-Loop Speedup (`src/render/software_rasterizer.cc`)**:
   - Replace per-pixel `TriangleEdge::At` multiplications with incremental row-stepped edge evaluation and skip per-pixel vertex-color perspective interpolation when all three triangle vertices share an identical color, reducing CPU raster time on ESP32-P4 without changing public APIs, stack budgets, or pixel output.

## Scope & Non-Goals

- **In Scope**:
  - Portrait iPod Classic layout and interactive Click Wheel inside `examples/apps/l1_cover_flow/` (landscape `width >= height` unchanged).
  - `examples/platforms/m5stack_tab5_esp32p4/` host support for `l1_cover_flow` (native portrait `rotation = 0`, touch, `FrameArena`, scratch buffers, ESP-IDF build verification).
  - Internal `DrawMeshTriangle` hot-loop optimization in `src/render/software_rasterizer.cc` preserving existing `test_effects` and release gates.
  - Headless portrait `720×1280` verification (both browse and flipped tracklist states, plus zero-dirty static wheel check) and `sdl_gles` portrait verification.
- **Non-Goals**:
  - Multi-theme skin switchers (Black/U2/custom stickers) or adding host-specific shell fields to `IExampleApp`.
  - Building full iPod menu hierarchies (Music/Settings/Games/Now Playing screens) beyond Cover Flow, tracklist flip, and Play/Pause status toggling.
  - Adding new public C++20 APIs to `mcui::render`, `mcui::core`, or `mcui::kit`, or introducing chip-specific PPA/PIE assembly into core library sources.

## Capabilities

### New Capabilities
- None.

### Modified Capabilities
- `l1-render`: Extend the `l1_cover_flow` flagship example requirements with the portrait iPod Classic layout (upper 4:3 LCD + lower interactive Click Wheel over a flat solid background, landscape unchanged) and M5Stack Tab5 ESP32-P4 host build support.

## Impact

- **Public C++20 API / ABI**: Zero changes to `include/mooncake_ui/`.
- **Memory Budget**: Zero impact on `headless` minimal builds; zero implicit heap symbols in `libmcui_render.a` / `libmcui_core.a`; all `src/render/` stack frames remain <= 1024 B. On Tab5 (`720×1280`), the cached Click Wheel surface resides in PSRAM alongside Cover Flow's existing textures and generates zero per-frame dirty area when untouched.
- **Cross-Layer Impact**: Strictly respects `mcui::kit -> mcui::core -> mcui::render -> HAL / Backend`.
