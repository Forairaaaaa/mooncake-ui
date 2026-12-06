# Design: Material 3 Expressive Chat Example (`l1_m3_chat`)

## Context

`l1_m3_chat` demonstrates high-freedom, organic 2D UI rendering using `mcui::render` + `mcui::core::SpringState` without per-frame vector rasterization or library changes. It reproduces the Material 3 Expressive three-speaker chat aesthetic on rectangular screens (`490×360` reference aspect, desktop `sdl`/`sdl_gles`, `headless`, and M5Stack Tab5 `720×1280` portrait).

## Visual & Color Specification

Ice Cyan is the default and retains the reference palette's source colors. The scene has a floating
theme switcher above the chat feed. James uses Lora Bold, Me uses Plus Jakarta Sans Medium, and
Aisha uses Playpen Sans Semibold. Left speakers have sender labels and flat circular avatars.

| Theme | Backdrop / toolbar / border | James fill / ink / label | Me fill / ink | Aisha fill / ink / label |
| --- | --- | --- | --- | --- |
| Ice Cyan | `#e3f8ff` / `#ceeefc` / `#b3e1f5` | `#b1b2ff` / `#141474` / `#5b737b` | `#03c5ff` / `#00347c` | `#b4dcff` / `#1a4e78` / `#587179` |
| Sakura Berry | `#fff0f5` / `#fce0ea` / `#f5c6d8` | `#f4b8d4` / `#5c1036` / `#7d5665` | `#ff6b9e` / `#4a001e` | `#ffd0b8` / `#5c2208` / `#7d5665` |
| Matcha Botanical | `#eafbe9` / `#d5f2d4` / `#b5e3b3` | `#b4e4b0` / `#114217` / `#4e6d54` | `#3ad66e` / `#053816` | `#bee9d6` / `#0d4732` / `#4e6d54` |
| Sunlit Amber | `#fff6e5` / `#fce9c8` / `#f2d29d` | `#ffd099` / `#542800` / `#7a6248` | `#ffab2e` / `#472100` | `#ffe187` / `#4d3300` / `#7a6248` |
| Dusk Midnight | `#12131c` / `#1f2233` / `#323752` | `#433e85` / `#ebe9ff` / `#98a0bc` | `#009ce0` / `#e8f9ff` | `#284c75` / `#dceeff` / `#98a0bc` |

`Quantized565()` gives opaque sprite interiors and primitive fills matching color values on
both RGB565 and 32-bit hosts. James and Aisha use simplified flat-illustrated circular character
portraits (warm sand/terracotta for James and vibrant orchid/plum for Aisha, built from clean flat
geometric shapes without gradients or micro-detail), with the outer circle 4×4 supersampled
against the active theme backdrop.

## Floating Theme Switcher

The centered toolbar sits `Px(10)` from the top. It is `Px(44)` tall with a full pill radius
and a one-pixel tonal stroke. Each swatch derives its primary and check colors from Me's fill
and ink and its secondary color from James's fill. The unselected swatch is a two-tone circle
with diameter `d`. Selection expands it to `round(1.55 * d)` and reduces its corner radius to
`round(0.34 * d)`. A `kFastSpatial` spring drives each swatch independently, and live swatch
widths determine button placement. Two antialiased lines form the checkmark.

The toolbar captures a pointer that starts inside its vertically padded hit area. Releasing
inside that area selects the corresponding swatch. Left and Right cycle the five themes with
wraparound. Chat gestures, playback, and scroll springs keep their own state across switches.

The feed begins at the toolbar's bottom plus `Px(8)`. The first message uses that inset, and its
sender header remains visible at the top of the scroll range. A canvas clip bounds feed damage
below the toolbar. Toolbar DrawIDs occupy `2–22` and bubbles begin at `32`.

## Geometry & Responsive Scaling

Parameterized from the `490 px` reference width (`scale = clamp(width / 490.0f, 0.75f, 1.85f)`):
- Avatar diameter: `38 * scale`, left margin `8 * scale`, bottom-aligned to the last bubble of a left-speaker group.
- Left bubble body left edge: `57 * scale`; protruding bottom-left tail extends `7 * scale` left to `50 * scale`.
- Right bubble body right edge: `width - 21 * scale`; protruding bottom-right tail extends `7 * scale` right to `width - 14 * scale`.
- Large outer corner radius: `R_big = round(25 * scale)` (clamped to `height / 2`).
- Grouped inner corner radius: `R_small = round(5 * scale)`.
- Grouped vertical gap (same sender): `4 * scale`; turn-change gap: `18 * scale` (+ `18 * scale` name header for left speakers).
- Bubble padding: `pad_x = 20 * scale`, `pad_y = 14 * scale`; max body width wraps naturally into 1–3 lines.

## Cached SDF Sprite + Primitive Fusion Architecture

The sprite cache bakes curved silhouettes with 4×4 supersampling into `kRgb565` `OwnedSurface`
stamps pre-composited onto the active backdrop. Skin sampling stores a 0–16 coverage count per
texel. Switching themes recolors each atlas through a 17-entry palette, re-bakes the labels and
flat-illustrated avatar rims against the new backdrop, and invalidates both settled-bubble cache flags. Sprite and bubble buffers are
reused where available. Draw commands carry content versions for updated surfaces. Allocations
use `host.allocator`, with live rendering available when a sprite allocation fails.
1. **Outer `R_big` corner caps** per persona (`R_big × R_big` each for TL/TR/BL/BR).
2. **Inner-top corner morph strip** (`9` frames, `R_big × R_big`, smoothly morphing `R_big → R_small` for grouped continuation bubbles).
3. **Inner-bottom tail morph strip** (`13` frames, `(R_big + tail_out) × R_big`, smoothly morphing from tight `R_small` corner through organic concave-convex ear bloom into the full protruding tail silhouette matching the reference).
4. **Liquid fusion bridge strip** (`9` frames, `(tail_out + R_big) × gap_h`, bridging the `4 * scale` vertical gap along the sender's inner edge with a concave metaball pinch fillet that separates cleanly as a newly fused consecutive bubble settles).
5. **Pre-baked flat-illustrated character avatars** (`avatar_d × avatar_d` `kRgb565` for James and Aisha).

The live bubble path tiles the silhouette with 3 opaque `FillRect`s (center horizontal band, top middle bar, bottom middle bar) and 4 `BlitSurface` (`BlendMode::kSrc`) corner/tail stamps. It also records a transient fusion bridge when visible and draws the 4-bit `BitmapFont` lines over the body. Every command carries a stable DrawID so `DirtyTracker` updates moving or morphing regions and returns `kIdle` between messages.

On Tab5, once a visible bubble's top, tail, entry, ink, and bridge springs have all settled, the app records the same body and text commands into a local display list. `OwnedSurface::RenderTo` composites them onto the backdrop in a `(width + tail) × height` RGB565 surface allocated through the host allocator. Scrolling replays it as one versioned `kSrc` blit. A continuation invalidates the preceding bubble's cache immediately so its tail retracts through the live path. The grouped bubble rebakes into the same allocation after settling. The history ring frees surfaces on eviction or slot reuse, and shutdown releases the remaining surfaces.

The sender labels are baked into tight RGB565 surfaces for each selected palette. Cache allocation failure leaves the affected drawing on the live path. The optimization defaults on for ESP-IDF RGB565 targets with a clear avatar gutter, and headless verification enables it with `-DMCUI_M3_CHAT_RGB565_CACHE=1` in the C++ flags. GLES retains live glyph blending at 32-bit precision.

## Material 3 Expressive Motion & Conversation Script

Uses Google's official Material 3 Expressive spring tokens (`mass = 1`, `damping = 2 * zeta * sqrt(stiffness)`):
- `kFastSpatial`: `stiffness = 800`, `zeta = 0.6` (`damping = 33.94`) — tail bloom/retract, corner tightening, liquid bridge pinch-off.
- `kDefaultSpatial`: `stiffness = 380`, `zeta = 0.8` (`damping = 31.19`) — bubble slide/pop entry, avatar glide to newest grouped bubble.
- `kSlowSpatial`: `stiffness = 200`, `zeta = 0.8` (`damping = 22.63`) — smooth feed scroll upward as new messages arrive.
- `kFastEffects`: `stiffness = 3800`, `zeta = 1.0` (`damping = 123.29`) — critically damped opacity fade-in.

A 30-message original embedded-UI group chat loops across James, Me, and Aisha, mixing single bubbles, 2-bubble bursts, and a 3-bubble rapid stack with organic cadence (`560–780 ms` intra-group double/triple texts, `1,120–2,480 ms` cross-speaker turns, and a `2,960 ms` pause before looping). Tapping/clicking or pressing Space/Enter immediately advances to the next message; dragging, wheel scrolling, or Up/Down keys drive L2 `mcui::core::ScrollState` (inertial fling deceleration, elastic overscroll resistance, and `kDefaultSpatial` bounce-back), pausing automatic playback until the feed settles still at the bottom for `900 ms`.

## Font Asset Baking (`prepare_assets.py`)

Downloads open-licensed Google Fonts (SIL OFL 1.1: `Lora-Bold`, `PlusJakartaSans-Medium`, `PlaypenSans-SemiBold` / `Fredoka-Medium`) into the build directory and bakes 4-bit `BitmapFont` C++ headers at compact (`1×`) and high-DPI (`1.5×` for Tab5 `720×1280`) sizes, automatically selecting the closest native baked size per display width so text renders crisp 1:1 with zero upscaling blur. Under `--offline`, falls back cleanly to system fonts (zero network calls).

## Platform Wiring

- `examples/platforms/headless/CMakeLists.txt`: add `l1_m3_chat` to `MCUI_HEADLESS_SUPPORTED_APPS`.
- `examples/platforms/sdl/CMakeLists.txt` and `examples/platforms/sdl_gles/CMakeLists.txt`: add `l1_m3_chat` to supported apps.
- `examples/platforms/m5stack_tab5_esp32p4/CMakeLists.txt` and `main/CMakeLists.txt`: add `l1_m3_chat` to supported apps, `asset_apps`, and `MCUI_TAB5_TOUCH=1` (no `MCUI_RENDER_EFFECTS` or `MCUI_RENDER_VECTOR` required, demonstrating pure base L1 speed!).

## Verification

- Headless pixel verification passed at `490×360` and `720×1280` with 16-row strips and 240 frames for both sets of fonts. A 1,400-frame `480×320` run also passed through a full script loop and ring-buffer pruning. All five runs reported zero mismatches.
- A host smoke test matched mid-fusion pixels at 30, 60, and 120 Hz and exercised allocator failure, repeated advances, touch drag, and wheel input. The SDL CPU and GLES hosts built with warnings treated as errors and ran with base L1. The GLES self-test passed in a separate effects-enabled build because the host's self-test exercises effects.
- The reference review checked the four-bubble composition, protruding tails, transient bridge, avatar landing position, and three-bubble stack. The palette converts to the nearest RGB565 colors consistently across fills and sprites so the corners stay seamless in both 16-bit and 32-bit hosts.
- With the cache enabled, all four 240-frame strip runs and a 1,400-frame portrait strip run reported zero mismatches. A separate comparison against the original renderer matched every pixel over 8,960 frames across both font sets, including scripted scroll, rapid advances, history eviction, narrow viewports, and failed cache allocations. The SDL and GLES demo builds passed with warnings treated as errors, and the GLES capture matched the original byte-for-byte.

### M5Stack Tab5

Built with Docker ESP-IDF 5.4, flashed via `/dev/cu.usbmodem1101`, and confirmed native `720×1280` portrait scanout and touch initialization. Vector and effects were disabled. The clean build emitted upstream ESP-IDF header warnings while compiling M5GFX.

The 115200-baud steady-state recording contained 20 complete one-second telemetry reports over 20.56 seconds. FPS counts frames that present dirty pixels, with idle frames excluded. The startup recording peaked at 62.9 submitted FPS before the feed filled. After that, scrolling regularly invalidated roughly two-thirds of the display, and render and present time limited frame rate.

| Metric | Min | Median | Max |
| --- | ---: | ---: | ---: |
| Submitted FPS | 5.9 | 8.0 | 12.9 |
| `render_us` | 37,331 | 43,727 | 45,067 |
| `present_us` | 19,099 | 22,264 | 23,447 |
| `dirty_rects` | 6 | 7 | 8 |
| `dirty_px` | 514,647 | 607,116 | 647,465 |
| `free_psram` (bytes) | 26,877,536 | 26,877,536 | 26,877,536 |
| `stack_hwm` (bytes) | 9,080 | 9,080 | 9,080 |

Both captures contained zero reported watchdogs, panics, underruns, or render and submission failures. Steady-state log: `/tmp/mcui_tab5_m3_chat_serial.log`.

After flashing the settled cache build, a second 115200-baud run recorded 20 complete telemetry reports over a 20.35-second steady-state interval. The following values are medians of the one-second reports.

| Metric | Original | Settled cache |
| --- | ---: | ---: |
| Submitted FPS | 8.0 | 8.9 |
| `render_us` | 43,727 | 37,620.5 |
| `present_us` | 22,264 | 22,267.5 |
| `dirty_rects` | 7 | 7 |
| `dirty_px` | 607,116 | 618,428.5 |
| `free_psram` (bytes) | 26,877,536 | 25,259,524 |
| `stack_hwm` (bytes) | 9,080 | 7,620 |

Median render time fell 14.0% and median submitted FPS rose 11.3%. Median free PSRAM fell by 1,618,012 bytes as cached bubbles filled the history ring. The capture reported zero watchdogs, panics, underruns, or render and submission failures. The steady-state capture is in `/tmp/mcui_tab5_m3_chat_cached_serial.log`.


### Task 4.2 verification

- The release gates passed 6/6 and the headless preset passed 17/17 CTest tests. The SDL and
  SDL GLES builds passed with warnings treated as errors, and the GLES offscreen smoke run
  rendered 255 frames.
- The four 240-frame strip runs reported zero mismatches at `490×360` and `720×1280` with
  both offline and cached Google OFL fonts. Four additional 1,450-frame runs at the same sizes
  exercised all five colors with pointer and keyboard events, rapid cycling, scrolling, and
  history eviction. They reported zero mismatches, with a peak of 51 recorded commands.
  Across 1,142 scroll and animation frames with a settled toolbar, no presented dirty rectangle
  intersected the toolbar.
- The Google OFL font review includes
  `/tmp/mcui_m3_chat_theme0_cyan.png`, `/tmp/mcui_m3_chat_theme1_sakura.png`,
  `/tmp/mcui_m3_chat_theme2_matcha.png`, and `/tmp/mcui_m3_chat_theme4_dusk.png`.
  Each capture has a matching `_dirty.png` overlay and JSON report.

The themed build flashed via `/dev/cu.usbmodem1101` and initialized native `720×1280` scanout
and touch. The default-theme playback capture at 115200 baud recorded 21 reports spanning
20.197 seconds. Median submitted FPS was 8.0, median render time was 28,696 µs, and median
present time was 16,868 µs. Stack high-water headroom was 7,364 bytes. The boot and steady-state
captures reported zero watchdogs, panics, underruns, or render and submission failures.
The steady-state log is `/tmp/mcui_tab5_m3_chat_themes_serial.log`.
