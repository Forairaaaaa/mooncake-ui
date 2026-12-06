# Tasks: `m3-expressive-chat-example`

## 1. Asset Baker & Expressive Fonts (`examples/apps/l1_m3_chat/`)
- [x] 1.1 Add `examples/apps/l1_m3_chat/prepare_assets.py` and `examples/apps/l1_m3_chat/CMakeLists.txt` to fetch SIL OFL Google Fonts (`Lora-Bold`, `PlusJakartaSans-Medium`, `PlaypenSans-SemiBold` / `Fredoka-Medium`) into the build downloads directory with deterministic `--offline` system-font fallback, baking 1x and 1.5x 4-bit `BitmapFont` tables into `l1_m3_chat_assets.h`.

## 2. Expressive Chat App & Cached Fusion Renderer (`examples/apps/l1_m3_chat/app.cc`)
- [x] 2.1 Implement `examples/apps/l1_m3_chat/app.cc` with the `#e3f8ff` backdrop, 3 personas (James `#b1b2ff`/`#141474`, Me `#03c5ff`/`#00347c`, Aisha `#b4dcff`/`#1a4e78`), simplified flat-illustrated circular avatars, 4x4 SDF pre-baked `kRgb565` corner/tail/fusion-bridge morph caches fused with non-overlapping opaque `FillRect` primitives, M3 Expressive spring physics (`kFastSpatial`, `kDefaultSpatial`, `kSlowSpatial`, `kFastEffects`), and the 30-message original embedded-UI group-chat choreography (single, 2-bubble, and 3-bubble groups with avatar gliding, L2 inertial scroll + pause/bottom-stillness auto-resume, and tap-to-advance).

## 3. Platform Host Integration
- [x] 3.1 Wire `l1_m3_chat` into `examples/platforms/headless/CMakeLists.txt`, `examples/platforms/sdl/CMakeLists.txt`, `examples/platforms/sdl_gles/CMakeLists.txt`, and `examples/platforms/m5stack_tab5_esp32p4/{CMakeLists.txt,main/CMakeLists.txt,README.md}`.

## 4. Verification, Visual Review & Tab5 Real-Hardware Benchmark
- [x] 4.1 Verify `CXXFLAGS=-Werror python3 tools/check_gates.py` (6/6 PASS), `openspec validate --all --strict`, `headless` `--verify-pixels` (`pixel_mismatches == 0`) at `490×360` and `720×1280` (both `--offline` and online fonts), export visual review PNGs covering single bubbles, mid-fusion, 2-bubble groups, and 3-bubble groups, verify `sdl` & `sdl_gles` builds, and flash + capture 20s 115200 serial telemetry on M5Stack Tab5 (`/dev/cu.usbmodem1101`) with zero watchdogs, panics, or underruns.
- [x] 4.2 Add official Material 3 Expressive reference URL header comment to `examples/apps/l1_m3_chat/app.cc` and add a top floating Material 3 Expressive theme-switcher toolbar with 5 dynamic color themes (Ice Cyan default, Sakura Berry, Matcha, Amber, Dusk Dark) using expressive circle-to-rounded-square/pill spring morphing, live sprite/bubble cache re-baking on switch, zero interference with chat scroll/tap, updated `design.md`, visual review PNGs across multiple themes, 6/6 release gates, headless `pixel_mismatches == 0`, and Tab5 hardware flash & verification.
