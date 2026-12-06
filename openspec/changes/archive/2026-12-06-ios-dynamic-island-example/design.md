# Design: iOS Music Dynamic Island Example (`l1_dynamic_island`)

## 1. Visual Architecture & Exact Proportions (`402 pt` iPhone 17 Pro Reference)

Pure, uncluttered presentation: **ONLY the Dynamic Island** anchored near the top of a clean solid canvas — Light mode `#FFFFFF` white / Dark mode `#000000` black — plus an understated bottom-right thin-outlined circular theme toggle (`44×44 pt`, inset `22 / 26 pt`, Moon in Light mode, Sun in Dark mode). **No status bar, no bottom dock, no drop shadow, and no fake camera lens dot.**

- **Scale factor (`s`)**:
  - Portrait (`height >= width`, e.g., `720×1280` Tab5): `s = width / 402.0f` (`1 pt ≈ 1.791 px`). Top inset `kTop = 14 pt`.
  - Landscape / compact (`width > height`, e.g., `480×320`): `s = min(width / 402.0f, height / 236.0f)`. Top inset `kTop = 14 pt`.
- **Backdrop & Dark Keyline**:
  - Light mode: pure `#FFFFFF` canvas (`Color::FromHex(0xFFFFFF)`), pure `#000000` island body.
  - Dark mode: pure `#000000` canvas (`Color::FromHex(0x000000)`) with a crisp `1.25 pt` `#3A3A3E` continuous-corner keyline stroke around the island (skipping redundant black fill when settled).

### Island States (Calibrated to iPhone 17 Pro / iOS 26.5 on `402 pt` width)

| State | Width (`pt`) | Height (`pt`) | Continuous Corner | Visual Anatomy |
| :--- | :---: | :---: | :---: | :--- |
| **`kIdle`** | `125.5` | `36.7` | `n_eff = 2.05` (`r = 18.35`) | Pure `#000000` continuous-corner capsule (plus `#3A3A3E` `1.25 pt` keyline in Dark mode) |
| **`kCompact`** | `186.0` | `36.7` | `n_eff = 2.05` (`r = 18.35`) | Leading `23×23 pt` continuous-corner album art + trailing 6-bar cover-tinted BPM-rhythmic waveform |
| **`kExpanded`** | `374.0` | `202.0` | `n = 2.50` (`reach = 57.0`) | `14 pt` side margin. **Header**: `62×62 pt` continuous-corner album art; vertically centered bold white title + `#8E8E93` artist; 6-bar BPM-rhythmic waveform on the right aligned with album art. **Scrubber** (`y = 114 pt`): inline tabular elapsed/remaining timestamps flanking a plump `7 pt` (`10.5 pt` while dragging) pill rail. **Controls** (`y = 159 pt`, `x = ±141, ±71, 0 pt`): solid rounded-tip Favorite star, bold solid Previous, Play/Pause, Next, and AirPlay-style audio output glyph. |

### Full-Scale 4× Supersampled Iconography
Icons are rendered at authentic iOS optical proportions via 4× supersampled 8-bit geometric alpha masks:
- `Previous` / `Next`: bold solid double rounded triangles (`36×21 pt`).
- `Play` / `Pause`: central anchor (`26×33 pt` rounded play triangle / `26×34 pt` twin rounded pause bars).
- `Favorite`: solid 5-point rounded-tip star (`26×25 pt`, inactive dim gray / active accent tint).
- `AudioRoute`: three bold `264°` concentric rounded arcs over a solid rounded bottom triangle (`24×24 pt`).
- `Moon` (`20×20 pt`) / `Sun` (`22×22 pt`): minimalist theme glyphs inside the bottom-right toggle button.

## 2. Unified Continuous Corners & Zero-Heap Hot Path

1. **Fast `powf`-Free Continuous-Corner Pipeline**:
   - The island silhouette uses a unified continuous-corner SDF LUT blending smoothly from the pill (`shape_q = 2`, `n_eff = 2.05`) to the expanded card (`shape_q = 20`, `n = 2.50`) using pure `u² → u²√u` math with zero `std::powf` calls.
   - Baked corner quadrants are drawn via 1:1 `Matrix2D::Translate` + `content_version` (`DrawTranslatedSurface` fast path), avoiding float bilinear resampling overhead during morphs.
2. **Zero-Bake Morphing Album Art**:
   - Steady Compact (`23×23 pt`) and Expanded (`62×62 pt`) album covers are pre-baked once per track with continuous-corner SDF antialiasing via `ctx.allocator`.
   - During live morphs, the cover transforms smoothly using `BlitTransform(..., BlendMode::kSrc, EdgeMode::kClamp)` (`DrawAxisAlignedRgb565Surface` dual-core fixed-point path), sustaining `107–292 FPS` on Tab5 with zero per-frame allocations and constant free PSRAM.

## 3. Fluid Interfaces Spring Physics & Choreography

1. **Underdamped Parameterized Springs** (`ω = 2π / duration`, `stiffness = ω²`, `damping = 2 * (1 - bounce) * ω`, fixed-substepped `<= 4 ms`):
   - **Expand (`Compact → Expanded`)**: organic asymmetric bloom (`w: 0.44 s / 0.22`, `h: 0.48 s / 0.26`, `top: 0.42 s / 0.18`, `corner: 0.46 s / 0.20`) with proportional inner layout scaling, fan-out, and wide overlapping fade-ins (`0.20→0.76`, `0.32→0.86`, `0.42→0.92`).
   - **Liquid Droplet Collapse (`Expanded → Compact`)**: authentic iOS droplet retraction (`w: 0.56 s / 0.50` pinching inward past Compact width with `-4 pt` top suction before rebounding smoothly to `186 pt` with a subtle vertical squish impulse).
   - **Interruptibility**: State transitions retarget live spring positions and inherit current velocities without timeline resets; finger micro-jitter during long-press is guarded so the expand spring is never hijacked by drag tracking.
2. **Per-Track BPM Rhythmic Waveform**:
   - Each of the 8 albums extracts a single cohesive perceptual cover-sampled waveform tint (`accent`) lifted cleanly for black readability, driving a 6-band rhythmic equalizer (kick / snare+vocal / syncopated hi-hat) with fast attack (`36/s`) and smooth gravity decay (`9.5/s`).

## 4. Authentic iOS Dynamic Island Gestures & Controls

- **In `kIdle`**:
  - Horizontal swipe (`|dx| > 28 pt` or `|vx| > 220 pt/s`) restores `kCompact` music activity (no tap-to-activate).
- **In `kCompact`**:
  - **Frame-0 touch anticipation**: immediate symmetric elastic swell (`+9.5~13 pt` width, `+2.4~4.4 pt` height, `top -1.2~2.2 pt`) while held.
  - **Touch and hold (`>= 220 ms`)**: blooms live into `kExpanded` while finger is held.
  - **Quick tap**: produces a subtle tactile micro-breath without expanding.
  - **Horizontal swipe**: rubber-bands and dismisses to `kIdle` (music continues silently).
- **In `kExpanded`**:
  - **Live upward drag**: compresses height (`-76 pt`), width (`-18 pt`), and top inset (`-5 pt`) with proportional content dim, committing liquid droplet collapse on release (`dy < -34 pt` or `vy < -220 pt/s`); subtle anchored downward stretch (`+18 pt`).
  - **Tap outside the card**: collapses back to `kCompact`.
  - **Direct playback controls**: Previous / Next (directional cover nudge + micro-breath + smooth accent transition), Play / Pause, Favorite Star, Audio Route, and interactive Scrubber drag (`7 → 10.5 pt` rail).
- **Theme Toggle & Keyboard**:
  - Bottom-right thin-outlined circle button (or `KeyCode::kBack`) crossfades smoothly between Light (`#FFFFFF`) and Dark (`#000000` + `#3A3A3E` keyline) modes.
  - Keyboard (`sdl` / `sdl_gles`): `Down` expands, `Up` collapses, `Left`/`Right` skips tracks, `Space`/`Enter` toggles play/pause, `Back` toggles theme.
- **Autonomous Demo Choreography**: Cycles deterministically through Idle, Compact, Expanded, track switch, play/pause, collapse, dismiss, and restore; pauses on any user pointer/key input and resumes after inactivity.
