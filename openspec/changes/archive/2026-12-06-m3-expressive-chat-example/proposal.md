# Proposal: Material 3 Expressive Chat Example (`l1_m3_chat`)

## Why

`mooncake-ui` needs a flagship 2D expressive UI showcase demonstrating L1 (`mcui::render`) drawing freedom and MCU-friendly caching craft outside 2.5D meshes. Material 3 Expressive chat bubbles combine asymmetric pill-to-tight corner morphing, protruding curved bubble tails, multi-bubble same-sender fusion, distinct per-persona typography and color tokens, and Google's physics-based spring motion scheme (`MotionScheme.expressive()`). Building this strictly with pre-baked anti-aliased SDF corner/tail/bridge morph sprites fused with basic opaque `FillRect` primitives proves that expressive, organic Android-grade UI can run smoothly at high frame rates even on a `720×1280` microcontroller (`M5Stack Tab5`, ESP32-P4) with zero per-frame vector rasterization and zero library-layer bloat.

## What Changes

- Add a new MIT-licensed example app `examples/apps/l1_m3_chat/` (`CMakeLists.txt`, `app.cc`, `prepare_assets.py`):
  - Renders the Material 3 Expressive chat canvas plus a top floating Material 3 Expressive connected theme-switcher pill (`5` dynamic color schemes: Ice Cyan default, Sakura Berry, Matcha Botanical, Sunlit Amber, and Dusk Dark) with spring-driven circle-to-rounded-square shape morphing on selection; no fake keyboard or input composer chrome.
  - Auto-plays a choreographed 30-message original embedded-UI group chat across James, Me, and Aisha with organic, varied cadence (snappy intra-group bursts, relaxed cross-speaker beats, and pause-while-scrolling until resting back at the bottom) to highlight multi-bubble grouping, tail-to-tight-corner morphing, liquid pinch-off fusion, and avatar gliding.
  - Uses official Material 3 Expressive spring physics tokens (`fastSpatial` `k=800, ζ=0.6`, `defaultSpatial` `k=380, ζ=0.8`, `slowSpatial` `k=200, ζ=0.8`, `effects` `ζ=1.0`) via `mcui::core::SpringState`.
  - Pre-bakes per-persona anti-aliased `kRgb565` corner caps, quantized corner/tail morph strips, liquid fusion bridge stamps, and circular portrait avatars once in `Init()`, fusing them with non-overlapping opaque `FillRect` primitives and baked 4-bit `BitmapFont` text.
  - Provides a build-time `prepare_assets.py` script that downloads SIL OFL Google Fonts (`Lora-Bold`, `PlusJakartaSans-Medium`, `PlaypenSans-SemiBold`) into the build directory and bakes 4-bit `BitmapFont` headers with clean offline open-licensed font fallback (`--offline`).
- Wire `l1_m3_chat` into `examples/platforms/headless/`, `examples/platforms/sdl/`, `examples/platforms/sdl_gles/`, and `examples/platforms/m5stack_tab5_esp32p4/`.
- Zero changes to public library headers (`include/mooncake_ui/`) or library runtime (`src/`).

## Capabilities

### Modified Capabilities
- `l1-render`: Add `l1_m3_chat` as a verified Material 3 Expressive headless, desktop, and Tab5 example showcasing cached SDF sprite + primitive fusion.

## Impact

- Affected directories: `examples/apps/l1_m3_chat/`, `examples/platforms/headless/`, `examples/platforms/sdl/`, `examples/platforms/sdl_gles/`, `examples/platforms/m5stack_tab5_esp32p4/`.
- Zero impact on `libmcui_render.a`, `libmcui_core.a`, or `libmcui_kit.a` binary size, stack budgets, or heap-symbol gates.
