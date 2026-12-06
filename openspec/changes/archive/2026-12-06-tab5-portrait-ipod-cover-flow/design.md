# Design: Portrait iPod Classic Cover Flow Mode & Tab5 (ESP32-P4) Host Integration

## Context

See `proposal.md` for motivation and scope. `examples/apps/l1_cover_flow/app.cc` already parameterizes its 4:3 Cover Flow stage (`kStageWidth = 320`, `kStageHeight = 240`) via `scale_`, `stage_left_`, `stage_top_`, `center_`, `stage_clip_`, and `viewport_clip_`. `examples/platforms/m5stack_tab5_esp32p4/` defaults to native portrait (`720×1280`, `rotation = 0`), submitting dirty rects via fast row `memcpy` without 90° PPA rotation overhead.

## Goals / Non-Goals

**Goals:**
- Preserve landscape (`width >= height`) `l1_cover_flow` layout, interaction, and visual parity while strictly retaining bit-exact `kPartialStrip` vs `RenderToSurface` parity (`pixel_mismatches == 0`), allowing both landscape and portrait targets to share the unified RGB565 surface, occlusion clipping, pre-scaled 1:1 HUD/caption, and L1 SWAR RGB565 mesh optimizations.
- Deliver an authentic, clean portrait iPod Classic layout (`height > width`) inspired by `tvillarete/ipod-classic-js` Silver edition, supporting both a flat solid panel mode (default on embedded Tab5 / `headless`, with no simulated outer corners or shell gradient) and an optional `MCUI_COVER_FLOW_SHELL_CHROME` rounded metallic chassis mode (default on desktop window hosts `sdl` / `sdl_gles`).
- Minimize per-frame dirty pixels on portrait displays so the static Click Wheel costs zero dirty area during Cover Flow animations.
- Support full capacitive touch interaction on the Click Wheel (ring angular scroll + 5 cardinal/center taps with visual press highlights) as well as direct touch on the upper LCD.
- Wire `l1_cover_flow` cleanly into `examples/platforms/m5stack_tab5_esp32p4/` with ESP-IDF build support and optimize L1 `DrawMeshTriangle` inner-loop arithmetic without altering public APIs or stack budgets.

**Non-Goals:**
- New public headers or APIs under `include/mooncake_ui/`.
- Multi-skin switching (Black/U2/custom stickers) or adding shell options to `IExampleApp`.
- Full multi-screen iPod menu navigation outside Cover Flow + tracklist + Play/Pause status toggle.

## Decisions

### 1. Adaptive Landscape vs Portrait Layout Inside `examples/apps/l1_cover_flow/`
- **Trigger**: `portrait_shell_ = host.caps.height > host.caps.width`.
- **Landscape (`!portrait_shell_`)**: Unchanged 4:3 full-screen layout math (`scale_ = min(W/320, H/240)`, centered full-screen white clear), sharing the same unified occlusion clipping, pre-scaled 1:1 status/caption, `kRgb565` card/cover surfaces, and L1 mesh fast paths as portrait mode.
- **Portrait (`portrait_shell_`) Geometry** (parameterized by `W = caps.width`, `H = caps.height`, illustrated at Tab5 `720×1280`):
  - **Optional Chassis Chrome (`MCUI_COVER_FLOW_SHELL_CHROME`)**:
    - Defined as a CMake option in `examples/apps/l1_cover_flow/CMakeLists.txt` (`option(MCUI_COVER_FLOW_SHELL_CHROME "Render rounded metallic iPod shell chrome in portrait mode" OFF)`), compiled as `MCUI_COVER_FLOW_SHELL_CHROME=0/1` on `mcui_example_l1_cover_flow`.
    - `examples/platforms/m5stack_tab5_esp32p4/` keeps it `OFF` (flat edge-to-edge matte panel for physical device bezel).
    - `examples/platforms/sdl/CMakeLists.txt` and `examples/platforms/sdl_gles/CMakeLists.txt` default `MCUI_COVER_FLOW_SHELL_CHROME` to `ON` (overridable via `-DMCUI_COVER_FLOW_SHELL_CHROME=OFF`) for desktop window showcase.
    - When `MCUI_COVER_FLOW_SHELL_CHROME == 0` (**Flat Panel Mode**): fill the full viewport with solid `#dcdcdc` (`Color::FromHex(0xdcdcdc)`) with stable command ID `1`, and compute shell bounds `shell_rect = {0, 0, W, H}` with zero outer chassis corners, drop shadows, or body gradient.
    - When `MCUI_COVER_FLOW_SHELL_CHROME == 1` (**Window Shell Chrome Mode**): clear the outer window backdrop with a clean neutral studio tone (`#1c1d21`), fit a centered classic iPod proportions chassis (`aspect ~ 0.60`, e.g., inset `pad = max(16, round(min(W, H) * 0.045f))`) with large rounded corners (`shell_r = round(shell_w * 0.095f)`), subtle vertical Silver metallic gradient (`#e5e5e5` top → `#d3d3d3` bottom), and subtle inset edge highlight/rim shading, pre-baked once into a static `OwnedSurface` (`shell_surface_`) or clipped backdrop with stable ID `1` so per-frame dirty updates still cover only the inner LCD region!
  - **Upper 4:3 Framed LCD Screen** (positioned relative to `shell_rect` with width `SW`, height `SH`):
    - Screen margin `mx = max(16, round(SW * 0.055f))` (at 720 flat: `40px`), top margin `my = max(16, round(SH * 0.035f))` (at 1280 flat: `45px`).
    - Bezel border thickness `bezel = max(3, round(SW * 0.011f))` (at 720: `8px`), outer bezel corner radius `bezel_r = max(6, round(SW * 0.018f))` (at 720: `13px`), bezel color `#101012`.
    - Inner LCD size fits `max_lcd_w = SW - 2 * (mx + bezel)` and `max_lcd_h = round(SH * 0.40f)` while preserving exact `4:3` (`320:240`) aspect ratio:
      `scale_ = min(max_lcd_w / 320.0f, max_lcd_h / 240.0f)` (at 720×1280 flat: `scale_ = 1.95`, LCD = `624×468`, outer black frame = `640×484`, centered at `x = 40, y = 45`).
    - Paint the black frame with a stable `RoundRect` (ID `2`) and the inner LCD white backdrop with a stable `FillRect` (ID `3`) inside `stage_clip_`, then render the Cover Flow carousel, caption, and status bar inside `stage_clip_` exactly as in landscape mode.
  - **Lower Centered Silver Click Wheel** (positioned relative to `shell_rect`):
    - Remaining vertical space inside `shell_rect` below the LCD frame: `wheel_region_top = frame_bottom`, `wheel_region_h = shell_rect.Bottom() - wheel_region_top` (at 720×1280 flat: `y = 529..1280`, height `751px`).
    - Wheel diameter `wheel_d = min(round(SW * 0.64f), round(wheel_region_h * 0.72f))` (even integer; at 720×1280 flat: `460px`, outer radius `R = 230px`).
    - Center button diameter `center_d = round(wheel_d * 0.375f)` (at 720×1280 flat: `172px`, inner radius `r = 86px`).
    - Center point `(shell_rect.x + SW / 2, wheel_region_top + wheel_region_h / 2)` (at 720×1280 flat: `(360, 904)`).
    - **Silver Palette (flat-panel harmonized)**:
      - Wheel outer ring fill: `#ffffff`
      - Wheel & center button crisp outline (1.5px anti-aliased): `#b8b8b8`
      - Center Select button fill (idle / pressed): `#e2e2e2` / `#cccccc` (with subtle 1px inner rim highlight/shadow baked into the wheel texture)
      - Cardinal glyph/label ink (`MENU`, `▶▶|`, `▶‖`, `|◀◀`): `#9c9c9c` idle, `#424242` when that sector is actively pressed.

### 2. Static Baked Click Wheel + Minimal-Dirty Press Feedback (`click_wheel.h` / `click_wheel.cc`)
- Extract a small, self-contained helper `ClickWheel` in `examples/apps/l1_cover_flow/click_wheel.{h,cc}`:
  - Owns one `OwnedSurface` (`wheel_surface_`, `kRgb565` or `kArgb8888`, sized to `(wheel_d + 4) × (wheel_d + 4)`).
  - Bakes the anti-aliased Silver wheel ring, subtle concentric divider/outline, center button, and vector-drawn `MENU` / `▶▶|` / `▶‖` / `|◀◀` icons once during `Init()` (using `SoftwareRasterizer` + `PathBuilder` / `BitmapFont` or crisp analytic SDF/vector paths so icons look sharp at any portrait DPI without extra font files).
  - During `Render()`, submits the cached `wheel_surface_` with a single stable DrawId (`20`) and `content_version = wheel_surface_.Version()`. Because the wheel surface is unchanged during Cover Flow animation, `DirtyTracker` excludes the entire lower half of the display (`dirty_pixels == 0` below the LCD).
  - When a user presses a wheel sector or center button (`pressed_zone_ != WheelZone::kNone`), `ClickWheel` either re-renders only on press/release edge (`wheel_surface_.MarkDirty()`) or draws a compact clipped highlight overlay with stable ID `21`, keeping idle and scrolling frames completely clean.
- **Touch State Machine (inspired by `tvillarete/ipod-classic-js`)**:
  - Zones: `kNone`, `kCenter` (`r <= r_inner`), `kMenu` (`[-135°, -45°)`), `kNext` (`[-45°, +45°)`), `kPlayPause` (`[+45°, +135°)`), `kPrev` (`[+135°, 180°]` or `[-180°, -135°)`).
  - Ring drag threshold: `pan_threshold_px = max(10.0f, wheel_d * 0.032f)` (at 460px wheel: `~15px`). Once exceeded after `PointerDown` in the ring, switch to `scrolling_ = true` and clear button press highlight.
  - Angular detent threshold: `24°` (`0.419 rad`) per album or track step, wrapping `dtheta` into `(-π, π]`. Coalesced events deliver every detent to the app, and the browse path limits target lead to two albums.
  - Touch-down arrests coasting, and motion opposite the current browse direction can brake before the next detent. A 90 ms pause targets the centered album. The pause check uses a signed timestamp difference to handle timer rollover and reject an update timestamp earlier than the input event. Release uses up to 0.35 album of velocity lookahead.
  - Tap dispatch on `PointerUp` when `!scrolling_` and release stays within the same pressed zone:
    - `kCenter`: calls `Toggle()` when browsing; when tracklist is open, toggles playback (`playing_ = !playing_`) or selects track and updates status bar.
    - `kMenu`: closes tracklist (`KeyCode::kBack` behavior).
    - `kNext` / `kPrev`: `MoveSelection(+1)` / `MoveSelection(-1)`.
    - `kPlayPause`: toggles `playing_`, re-paints status bar icon (`▶` green/blue play triangle vs `‖` blue pause bars) and bumps `status_bar_` version.
- **Status Bar Play/Pause State**:
  - Extend `PaintStatusBar(OwnedSurface&, bool playing)` in `app.cc` so `playing == false` draws the existing blue pause bars (`‖`, preserving the existing headless PNG baseline verbatim when `playing_` starts `false`) and `playing == true` draws a crisp classic blue play triangle (`▶`).

### 3. M5Stack Tab5 (ESP32-P4) Host Wiring (`examples/platforms/m5stack_tab5_esp32p4/`)
- **`CMakeLists.txt`**: Add `l1_cover_flow` to `MCUI_M5STACK_TAB5_ESP32P4_SUPPORTED_APPS`.
- **`main/CMakeLists.txt`**:
  - Add `l1_cover_flow` to `asset_apps`.
  - Define `MCUI_TAB5_TOUCH=1` when `MCUI_EXAMPLE_APP` is `l3_settings` or `l1_cover_flow`.
  - When `MCUI_EXAMPLE_APP STREQUAL "l1_cover_flow"`, verify `CONFIG_MCUI_RENDER_EFFECTS` and `CONFIG_MCUI_RENDER_VECTOR` are enabled (fail with an actionable CMake message pointing to `sdkconfig.defaults.cover_flow` if disabled).
- **`sdkconfig.defaults.cover_flow`**: Small defaults overlay enabling `CONFIG_MCUI_RENDER_EFFECTS=y` and `CONFIG_MCUI_RENDER_VECTOR=y` (used via `-DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.cover_flow"`).
- **`main/main.cc`**:
  - Keep `backend.Init()` default (`rotation = 0`, native `720×1280` portrait).
  - Allocate `FrameArena` (`64 KiB` in internal/PSRAM heap via `StdHeapAllocator`) and bind it to `Canvas(list, ..., &arena)` every frame (resetting `arena.Reset()` right after `compositor.RenderFrameSwap(list)`).
  - Under `#if MCUI_RENDER_VECTOR`, allocate `VectorScratch` (`64 KiB`) and attach via `rasterizer.SetVectorScratch(...)`.
  - Under `#if MCUI_RENDER_EFFECTS`, allocate `EffectsScratch` (`128 KiB`) and pass in `config.effects_scratch`.
  - Use `allocator` for `app.Init(...)` unconditionally whenever an app needs it (pass `&allocator` for all apps, not only `kEnableTouch`, keeping `StdHeapAllocator` explicit).
  - Ensure `kDisplayListCapacity = 256` when touch/Cover Flow is active.
- **`README.md`**: Document the `l1_cover_flow` Tab5 build command using `SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.cover_flow"`.

### 4. L1 Mesh Rasterization on Single-Precision Targets

- Keep the existing RGB565 rectangle shortcut. For other RGB565-target meshes, recognize a vertical trapezoid from two triangles with four distinct corners and a shared diagonal. Preserve mirrored UVs, both triangulations, and the rectangular or round clip. The shortcut requires SrcOver, no alpha mask or dither, and a valid RGB565 or premultiplied ARGB8888 source.
- Set up 16 columns at a time for bilinear sampling and eight for nearest sampling. Normalize the two depths by their maximum and use a single-precision reciprocal per column for perspective texture U and horizontal lighting. Anchor V and alpha at the first covered row of the unclipped column so strip and full-frame rendering evaluate the same fixed-point expression. Bilinear V and alpha use 16.16. Nearest V uses a double-precision slope and rounds both the origin and increment to 32.32. Bias varying spans by their rounding error bound so exact integral V samples select the same row as the generic triangle path. A projected trapezoid with matching side height–depth products uses one vertical span. Other eligible trapezoids keep their original triangle diagonal and use a separate slope on each side.
- For single-span meshes with clamped edges and grayscale tint, process each RGB565 column with incremental V and alpha. Bilinear sampling and tint use packed 32-bit RGB565 lanes with five fractional bits. Opaque pixels store directly, and translucent pixels use packed SrcOver with a screen-anchored 2×2 rounding pattern to smooth reflection gradients. Flat unlit quads share V across each row and bulk-fill runs backed by solid texels.
- Retain the original channel sampler for other inputs, including colored tint, round clips, swapped output and transparent edges. Transparent edges retain the bilinear weights of the in-bounds texels.
- Generic triangles use float interpolation within 4096 screen coordinates, bounded UVs, and a depth ratio up to 10,000. Compute one reciprocal for the interpolated perspective weight. Use the original double-precision edge equation only to resolve ambiguous coverage near an edge. Extreme inputs keep double interpolation and the existing guarded incremental edge stepping. Keep the stack of triangle setup, scanline processing, and shading bounded on the Tab5 cross-compiler as well as host builds.
- Measure the final firmware with the Tab5 hardware task watchdog enabled and the original 13-cover catalog. Capture 20 seconds at 115200 baud and record FPS, render and present times, dirty rectangles and pixels, free PSRAM, task stack high-water mark, and any logged watchdog, panic, or underrun. Compare the mesh and affine overlay costs using a temporary instrumented build.

### 5. Reduce Cover Flow Overdraw and Cache Overlays

- Clip the left and right edges of a sleeve only when a later opaque face fully covers the occluded interval. The test compares both projected vertical edges at each end of the overlap and insets the occluder by one pixel in X. All front faces are drawn after all reflections, so a reflection can use any opaque face in the pass as an occluder. Reflection alpha never hides geometry.
- Bake the caption at display scale when the selected album changes. The ink rectangle uses an integer 1:1 translation, with the existing opacity ramp applied during the flip. Bake the opaque status bar into a display-sized RGB565 surface at initialization and when playback toggles.
- Store the fallback cover and tracklist card as RGB565. The card retains its original geometry, colors, and text layout through the flip.

### 6. Opt-In iPod Classic Shelf, Wing, and Card Caching (`MCUI_COVER_FLOW_SHELF_CACHE`)

- The shared Cover Flow app defaults `MCUI_COVER_FLOW_SHELF_CACHE` to `OFF`. The Tab5 Cover Flow host opts in and accepts an explicit `OFF` for A/B benchmarking. Capable hosts (desktop `sdl`, `sdl_gles`, default `headless`) continue recording full live 2-pass bilinear meshes by default with zero quality compromise.
- **No reflection hiding**: Never drop side reflections during rapid scrolling or flip transitions. Instead, preserve all visible reflections continuously using three iPod Classic-style `kRgb565` caches allocated via `host.allocator` (with graceful live fallback if any allocation fails and clean teardown in `Shutdown()`):
  1. **Per-album combined shelf sprite cache (`256 × 379` `kRgb565`, left & right)**: Pre-baked per album (up to 16 cached entries, warmed at `Init()`) with the same 256 horizontal texels and U range as the live cover, 32 bytes of row padding to reduce cache conflicts during column replay, canonical shelf lighting (`252 ↔ 185`), and the vertically mirrored `0.30 → 0` reflection pre-composited onto `#ffffff` white. Any sleeve with `turn >= 0.75` (covering all left and right side sleeves even during maximum fast-burst `flow_lean_`) draws in a single opaque all-white-tinted `BlitQuad` using the unlit RGB565 fast path in `DrawRgb565MeshTile`. Live turning sleeves (`turn < 0.75`) remap `turn_eff = min(turn / 0.75, 1.0)` so lighting and reflection opacity are C⁰-continuous across the handoff, and clip farther reflections against closer non-fading sleeves to eliminate reflection overdraw and overlap popping.
  2. **Flip wing backdrop cache (`left_wing_` + `right_wing_`, tight-bounded `kRgb565`)**: When `flip > 0` and side slots are settled, bake the left and right side sleeve stacks (including all `kBilinear` faces and reflections over `#ffffff`) once per `flip_item_` and blit them shifted by `±round(12 * flip * scale_)` (clipped against the opaque hero face) throughout opening, open tracklist, and closing. Handoff at `flip = 0` is pixel-identical to the settled browse frame.
  3. **1:1 screen-scaled open card cache (`card_screen_`, `kRgb565`)**: When the tracklist card is settled flat (`flip == 1.0`, `yaw == 0`), size the surface to the live quad's exact pixel-center bounds. Bake the original bilinear quad with the target origin set to those bounds and submit a 1:1 `BlitSurface` at that origin. The cache and the live fallback have the same pixel coverage and sampling phase.
- During active motion in cached builds, use `SampleMode::kNearest` on the pre-filtered sprites and live turning sleeves, restoring `SampleMode::kBilinear` on settle so resting frames are razor-sharp and `DirtyTracker` transitions cleanly to idle once settled.
- The warmed album entries retain the existing display-scale title and artist caption cropped to its ink bounds. The first phase capture showed a new caption bake on each album crossing during the burst, with a median of 91,702 µs of render time for burst frames. In the initial Pass 4 build, reusing the identical caption pixels reduced the burst median to 40,067 µs. The single-caption live path remains available when an entry cannot retain its caption.

### Tab5 hardware results

ESP-IDF 5.4, ESP32-P4 v1.3 at 360 MHz, native portrait, 13 real album covers, serial at 115200 baud. The table excludes the startup telemetry interval, which includes the first full-screen paint.

| Metric | Baseline | Pass 1 | Pass 2 | Pass 3 | Pass 4 after re-review |
| --- | ---: | ---: | ---: | ---: | ---: |
| FPS range | 0.1 | 2.6–3.8 | 2.0–14.4 | 2.0–20.4 | 1.9–23.8 |
| Median FPS | 0.1 | 3.2 | 8.0 | 11.6 | 15.3 |
| Median render time (µs) | 13,001,196.5 | 285,503 | 64,677 | 44,204 | 37,971 |
| Render time range (µs) | 11,349,057–13,133,378 | 245,815–345,944 | 44,562–117,078 | 34,181–68,342 | 26,647–49,745 |
| Display present time range (µs) | 7,153–9,406 | 7,613–9,319 | 6,308–9,082 | 6,285–8,965 | 6,617–8,954 |
| Dirty rectangles | 1 | 1 | 1 | 1 | 1 |
| Dirty pixels | 227,760–259,584 | 232,252–263,640 | 181,142–260,707 | 174,472–254,571 | 171,100–246,629 |
| Free PSRAM (B) | 21,079,632 | 21,079,632 | 21,419,592 | 21,354,056 | 14,625,696–15,051,684 |
| Task stack high-water mark (B) | 5,988 | 6,084 | 5,348 | 5,332 | 4,100 |

The 20-second second-pass capture recorded zero task watchdogs, panics, or logged underruns. The demo includes periods with few dirty frames while the tracklist is open. The peak telemetry interval reached 14.4 FPS, below the 20 FPS acceptance target.

The separate instrumented build measured the caption at 0.817–1.371 ms per draw, the full status bar at 1.199 ms on startup, and the near-full-size flipped card at 24.586–30.798 ms per draw. The first-pass instrumented build measured 47.471–50.742 ms for the caption, 33.229 ms for the startup status bar, and 127.532–146.282 ms for the flipped card. The final software rasterizer stack maxima were 976 B on host Clang and 928 B on ESP32-P4 GCC.

All six release gates passed. Landscape 480×320 at 180 frames and portrait 720×1280 at 60 and 180 frames in both shell modes each passed with zero strip-to-full-frame pixel mismatches. Eight browse, cruise and flip samples matched the same renderer with occlusion clipping disabled byte-for-byte across both orientations. The SDL/GLES self-test and 60- and 180-frame portrait captures passed.

The third-pass trial with nearest sampling and all reflections peaked at 19.5 FPS. The final rapid-motion reflection limit increased the measured peak to 20.4 FPS. The 20-second final capture at 115200 baud recorded zero task watchdogs, panics, or logged underruns. The FPS range includes idle tracklist intervals.

Pass 3 passed all six release gates and the SDL/GLES self-test. The rasterizer stack maxima were 976 B on host Clang and 928 B on ESP32-P4 GCC. At both 480×320 and 720×1280, headless proxy `ON` and `OFF` runs passed strip-to-full-frame verification and produced byte-identical settled images at frames 180 and 240. A command-level replay confirmed a dirty bilinear settle frame followed by idle after scrolling, opening, and closing. Default headless and SDL/GLES images matched Pass 2 byte-for-byte in the sampled states.

The initial Pass 4 build with half-width sprites peaked at 26.5 FPS, with a 17.45 FPS interval median, a median render time of 33,930.5 µs, and a 15.77 FPS median end-to-end burst cadence. The first Pass 4 review build used full-width sprites, 32.32 nearest V stepping, an exact projected card cache, and direct-coupled Click Wheel gestures. It peaked at 25.1 FPS, with a 16.4 FPS interval median, a median render time of 37,403.5 µs, and a 14.64 FPS median burst cadence. The re-reviewed build peaked at 23.8 FPS, with a 15.3 FPS interval median and a median render time of 37,971 µs. With the wing and card caches resident it retained 14,625,696 B of PSRAM (13.95 MiB).

The final firmware was built in the ESP-IDF 5.4 Docker image with the cached 13-album asset header and flashed to `/dev/cu.usbmodem1101`. The 20-second capture at 115200 baud produced 14 post-startup telemetry intervals with a median present time of 7,566 µs and zero logged watchdogs, panics, or underruns. Capture `/tmp/mcui_tab5_pass4_final_serial.log`.

The phase capture used an instrumented build that logged each dirty frame after presentation. Throughput is the median reciprocal of render plus present time. The median end-to-end fast burst cadence was 14.50 FPS, below the sustained 20 FPS target.

| Phase | Dirty frames | Render (µs, min / median / max) | Present (µs, min / median / max) | Render + present throughput (median FPS) |
| --- | ---: | ---: | ---: | ---: |
| Browse | 139 | 20,526 / 42,000 / 73,638 | 2,957 / 7,654 / 9,024 | 19.94 |
| Fast burst | 8 | 42,496 / 47,126.5 / 52,277 | 7,963 / 8,358 / 9,079 | 18.00 |
| Flip open | 24 | 25,907 / 35,877 / 67,637 | 7,664 / 9,148.5 / 10,663 | 22.37 |
| Open card | 32 | 28,679 / 32,515.5 / 49,675 | 7,212 / 8,463.5 / 9,782 | 24.35 |
| Flip close | 20 | 19,880 / 31,622.5 / 35,112 | 3,769 / 9,124 / 10,321 | 24.47 |

Capture `/tmp/mcui_tab5_pass4_phase_serial.log`. The throughput column excludes time between dirty frames, including touch polling, simulation, and idle time.

The nearest-sampling regressions compared both directions of V against separately submitted generic triangles at heights 3, 5, 7, 9, 11, and 1,000. A constant V just below an integral texel boundary continued to select the lower row throughout the quad. Alternating-column test art retained all 256 columns, with lighting and reflection opacity continuous at the 0.75 turn point for both yaw directions. Six full-frame comparisons with the card allocation deliberately refused matched the successful cache byte-for-byte at three tracklist states across both orientations. The real-cover portrait cache was 510 × 413 pixels. The Click Wheel event replay exercised direct detents, the two-album lead limit, touch-down, reversal, the 90 ms pause, release braking, and tracklist scrolling. The follow-up replay verified all four detents from a coalesced 100° move, braking on a 10° reversal, an update timestamp one millisecond earlier than the last move, and the 90 ms pause across timer rollover. The Tab5 serial capture exercised the automatic demo.

Pass 4 passed all six release gates, including the undefined heap symbol check, and the software rasterizer stack maxima were 976 B on Clang and 928 B on ESP32-P4 GCC. API skill references and all eight strict OpenSpec validation items passed. With both cache settings, all ten headless runs passed with zero strip-to-full-frame pixel mismatches across landscape 480×320 at 180 frames and flat and chrome portrait 720×1280 at 60 and 180 frames. The cache-off headless captures and the two SDL/GLES chrome captures matched Pass 2 or 3 byte-for-byte. The SDL/GLES self-test passed.

In both orientations a command-level replay exercised all three caches and reached zero dirty rectangles after scrolling, opening, and closing. An unshifted wing render matched the settled live shelf image byte-for-byte. Allocation fault injection exercised live fallback for each cache and verified that shutdown released every allocation. The five portrait review images used the same 13 real covers and showed a white floor, flush sleeve-to-reflection edges, and side reflections visible during scroll and flips.

| Review frame | Path |
| --- | --- |
| Settled browse, frame 95 | `/tmp/mcui_tab5_pass4_settled.png` |
| Opening flip, frame 105 | `/tmp/mcui_tab5_pass4_mid_flip_open.png` |
| Settled tracklist, frame 188 | `/tmp/mcui_tab5_pass4_open_card.png` |
| Closing flip, frame 284 | `/tmp/mcui_tab5_pass4_mid_flip_close.png` |
| Fast scroll, frame 334 | `/tmp/mcui_tab5_pass4_fast_scroll.png` |

## Exact Files to Add or Modify

### Added Files
- `examples/apps/l1_cover_flow/click_wheel.h`
- `examples/apps/l1_cover_flow/click_wheel.cc`
- `examples/platforms/m5stack_tab5_esp32p4/sdkconfig.defaults.cover_flow`

### Modified Files
- `examples/apps/l1_cover_flow/CMakeLists.txt` (add `click_wheel.cc` and the shell chrome and shelf cache options)
- `examples/apps/l1_cover_flow/app.cc` (portrait flat/chrome shell and Click Wheel, drive the play/pause icon, and share occlusion clipping and cached RGB565 assets across orientations)
- `examples/platforms/sdl/CMakeLists.txt` and `examples/platforms/sdl_gles/CMakeLists.txt` (default `MCUI_COVER_FLOW_SHELL_CHROME` to `ON` for desktop window showcase)
- `examples/platforms/m5stack_tab5_esp32p4/CMakeLists.txt`
- `examples/platforms/m5stack_tab5_esp32p4/main/CMakeLists.txt`
- `examples/platforms/m5stack_tab5_esp32p4/main/main.cc`
- `examples/platforms/m5stack_tab5_esp32p4/README.md`
- `src/render/software_rasterizer.cc` (single-precision triangle shading, fixed-point vertical trapezoid tiles, and paired reads for bilinear ARGB surface overlays)
- `tests/unit/test_effects.cc` (RGB565 lit-cover and premultiplied ARGB reflection comparison against generic triangles, with exact strip parity on rectangular and round targets)

## Ownership, Lifetime & Stack/Heap Constraints
- `ClickWheel::wheel_surface_` is allocated once via `host.allocator` during `CoverFlow::Init()` and destroyed in `CoverFlow::Shutdown()`.
- All `src/render/` functions remain strictly within the `1024 B` single-function stack gate and `0` undefined heap symbols in `libmcui_render.a`.
- `Tab5` `FrameArena` and scratch buffers are allocated once before the main loop and freed cleanly on exit; `arena.Reset()` runs after every `RenderFrameSwap`.

## Risks / Trade-offs
- **Rounding at clipping and strip boundaries.** Compute float triangle edge values using absolute pixel coordinates and allow double stepping only when the binary-grid test proves it exact. Check fixed-point bilinear output against the generic triangle renderer within one RGB565 channel LSB and require bit-exact strip parity.
- **Click Wheel touch sensitivity on 720×1280 glass vs desktop mouse** → Scale pan threshold from `wheel_d` and keep a `24°` detent angle so both finger drags on Tab5 and mouse drags on SDL feel deliberate without accidental button clicks.
- **Tab5 ESP-IDF `sdkconfig` caching across app switches** → Adding a clear CMake guard in `main/CMakeLists.txt` prevents confusing missing-symbol link errors if a developer switches to `l1_cover_flow` without `sdkconfig.defaults.cover_flow`.
