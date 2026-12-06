# l1-render Specification

## Purpose

Defines core L1 (`mcui::render`) safety, aliasing, stream lifetime, TTF glyph cache, and `FrameArena` invariants.

## Requirements

### Requirement: Offscreen and scratch alias checks cover BitmapFont metadata
The compositor SHALL reject any `RenderToSurface` target or `EffectsScratch` buffer that overlaps a referenced `BitmapFont` struct or its `glyphs[0..glyph_count)` table before clearing or writing pixels.

#### Scenario: Offscreen target overlaps BitmapFont descriptor or glyph table
- **WHEN** `RenderToSurface` is called with a `DisplayList` containing a `kText` command whose `BitmapFont` struct or `glyphs` array overlaps `target.ByteSpan()`
- **THEN** `RenderToSurface` returns `RenderStatus::kInvalidConfig` without modifying `target`

#### Scenario: Overflow-safe glyph table byte span
- **WHEN** `font->glyph_count * sizeof(Glyph)` would overflow `std::size_t` or `font->glyphs == nullptr` with non-zero count
- **THEN** alias checking does not invoke undefined behavior or wrap around

### Requirement: Compositor detects partially overlapping history and current DisplayList buffers
`Compositor::RenderFrame` and `Compositor::RenderFrameSwap` SHALL treat any partial byte-range overlap between `prev_` and `curr` command storage (or optional index tables) as history aliasing, invalidating full-frame dirty state and preventing `Swap` or overlapping `CopyFrom`.

#### Scenario: Partially overlapping DisplayList buffers in RenderFrameSwap
- **WHEN** `prev_` uses `[buf, buf + N)` and `curr` uses `[buf + 1, buf + 1 + M)` with `prev_.Data() != curr.Data()`
- **THEN** `RenderFrameSwap` invalidates the full frame instead of returning `RenderStatus::kIdle` with stale pixels, does not swap overlapping buffers, and invalidates history cleanly

### Requirement: MemoryReadStream prevents dangling ReadStream from rvalue temporaries
`MemoryReadStream::AsStream` SHALL only be callable on lvalue instances, rejecting rvalue calls at compile time.

#### Scenario: Lvalue call succeeds and rvalue call is rejected
- **WHEN** code calls `mem.AsStream()` on a named `MemoryReadStream` lvalue
- **THEN** compilation succeeds and returns a valid `ReadStream`
- **WHEN** code attempts `MemoryReadStream{data, size}.AsStream()` on a temporary rvalue
- **THEN** compilation fails due to the deleted rvalue overload

### Requirement: Two-phase frame-pinned TTF glyph cache preparation
`SoftwareRasterizer::PrepareFrame` SHALL pin all already-cached glyphs needed by visible `kTtfText` commands in the current frame before evicting any slot for cache misses, with zero implicit heap allocation.

#### Scenario: Earlier cache miss does not evict a cached glyph needed later in the same frame
- **WHEN** a 2-slot `TtfGlyphCache` holds glyphs `A` (older) and `B` (newer) and the next frame draws visible `kTtfText` commands requiring `C` followed by `A`
- **THEN** Pass 1 pins `A` before Pass 2 rasterizes `C`, so `C` evicts `B` instead of `A`, and `A` is reused without re-rasterization

### Requirement: Failed long Canvas::Text recording rolls back FrameArena
`Canvas::Text` overloads that copy strings longer than 24 bytes into `FrameArena` SHALL roll back the arena allocation if command recording fails.

#### Scenario: Duplicate ID or empty bitmap ink rewinds arena usage
- **WHEN** `Canvas::Text` copies a string longer than 24 bytes into `FrameArena` and then returns `false` due to duplicate ID, full `DisplayList`, or zero drawable bitmap glyphs
- **THEN** `FrameArena::UsedBytes()` returns to its pre-call value

### Requirement: Perspective-correct textured triangle mesh blitting (`kBlitMesh`)
Under `MCUI_RENDER_EFFECTS`, `mcui::render` SHALL provide `MeshVertex`, `MeshView`, `ProjectQuad3D`, `CmdType::kBlitMesh`, `Canvas::BlitMesh`, and `Canvas::BlitQuad` for rendering perspective-correct and deformable textured triangle meshes with per-vertex color/alpha modulation and zero implicit heap allocation.

#### Scenario: Perspective quad rendering without affine seam distortion
- **WHEN** `Canvas::BlitQuad` records a 4-vertex perspective-projected quad (produced by `ProjectQuad3D` with distinct positive `w` depths) sampling a checkerboard or striped `SurfaceView`
- **THEN** `SoftwareRasterizer` interpolates `(u/w, v/w, 1/w)` per pixel so texture straight lines remain continuous across the quad diagonal with no affine swimming artifact

#### Scenario: Common depth rescaling preserves perspective
- **WHEN** all three accepted homogeneous depths of a triangle are multiplied by a common positive factor
- **THEN** the triangle remains visible and perspective interpolation preserves its sampling and color modulation

#### Scenario: Per-vertex color and alpha modulation for reflections and depth shading
- **WHEN** `Canvas::BlitQuad` or `Canvas::BlitMesh` specifies differing per-vertex `MeshVertex::color` values (e.g., top alpha 120 fading to bottom alpha 0, or darkened RGB on receding edges)
- **THEN** `SoftwareRasterizer` linearly interpolates vertex RGBA (perspective-corrected when `perspective_correct == true`), modulates each sampled texel by the interpolated color and command `opacity`, and blends using `cmd.blend_mode`, `dither`, and `alpha_mask`

#### Scenario: Canvas 2D transform stack applies cleanly to mesh vertices
- **WHEN** `Canvas::BlitMesh` or `Canvas::BlitQuad` is called while a non-identity `Canvas` 2D transform is active
- **THEN** each vertex `(x, y)` is transformed by the active `Canvas` 2D transform before computing tight screen-space `bounds`, and if a `FrameArena` is bound the transformed vertices (and indices) are copied into `FrameArena`; if no `FrameArena` is bound while a non-identity `Canvas` transform is active, recording returns `false` without mutating the `DisplayList`

#### Scenario: FrameArena rollback and capacity/validation rejection under `-fno-exceptions`
- **WHEN** `Canvas::BlitMesh` is given invalid `src`, `vertex_count < 3`, `index_count < 3`, `index_count % 3 != 0`, out-of-range vertex index, non-finite coordinates, `w <= 0` (when `perspective_correct` is enabled), exhausted `FrameArena`, or duplicate/full `DisplayList`
- **THEN** recording returns `false`, leaves `DisplayList` unchanged, and rolls back `FrameArena::UsedBytes()` to its pre-call value

#### Scenario: Content hashing detects mesh geometry and vertex-color changes for DirtyTracker
- **WHEN** two frames emit `kBlitMesh` commands with the same ID and source surface pointer, and any vertex position, `w`, `u`, `v`, vertex `color`, or triangle index changes
- **THEN** `DrawCmdContentEquals` returns `false` via the command's stored 64-bit `mesh_hash` and `DirtyTracker` marks the union of old and new bounds dirty

#### Scenario: Offscreen and scratch alias checks cover mesh vertex, index, and source buffers
- **WHEN** `RenderToSurface` or `Compositor` receives a `kBlitMesh` command whose `src`, `vertices`, or `indices` byte ranges overlap `target`, `secondary`, or `EffectsScratch`
- **THEN** rendering returns `RenderStatus::kInvalidConfig` before modifying pixels, with overflow-safe byte-span math

#### Scenario: Strip-mode and full-frame pixel parity for `kBlitMesh`
- **WHEN** a `DisplayList` containing `kBlitMesh` commands is rendered via `Compositor` in `kPartialStrip` mode (e.g., 16-row strips) and compared against `RenderToSurface` full-frame output
- **THEN** pixel output matches bit-for-bit across strip boundaries, including the axis-aligned RGB565 bilinear quad fast path

### Requirement: Declarative rounded backdrop blur (`kBackdropBlur`)
Under `MCUI_RENDER_EFFECTS`, `mcui::render` SHALL provide `BackdropBlurParams`, `CmdType::kBackdropBlur`, and `Canvas::BackdropBlur` to record self-contained frosted-glass regions directly in `DrawCmd` without requiring `FrameArena` or opaque `user_data` pointers.

#### Scenario: Declarative frosted glass without FrameArena
- **WHEN** `Canvas::BackdropBlur` is called on a `Canvas` with `arena == nullptr` and valid `BackdropBlurParams` (`radius`, `corner_radius`, `tint`, `noise_amplitude`, `noise_seed`)
- **THEN** `Canvas::BackdropBlur` records a `CmdType::kBackdropBlur` command directly into `DisplayList` and `Compositor` / `RenderToSurface` renders the blurred, tinted, noise-dithered backdrop using `EffectsPlan` padded tiling

#### Scenario: Anti-aliased rounded-corner backdrop blur
- **WHEN** `BackdropBlurParams::corner_radius > 0`
- **THEN** pixels strictly outside the rounded rectangle of `cmd.bounds` preserve the unblurred underlying background verbatim, pixels strictly inside receive the full blurred+tinted+noised backdrop, and corner-edge pixels blend smoothly according to analytical rounded-rect coverage

#### Scenario: Exact DirtyTracker value diffing and neighbor damage propagation for `kBackdropBlur`
- **WHEN** consecutive frames emit `kBackdropBlur` with the same ID and bounds and change `radius`, `corner_radius`, `tint`, `noise_amplitude`, or `noise_seed` (even with `content_version == 0`)
- **THEN** `DrawCmdContentEquals` returns `false` and `DirtyTracker` invalidates the affected area
- **WHEN** a background command changes within `params.radius` pixels outside a `kBackdropBlur` region while the `kBackdropBlur` command itself is unchanged
- **THEN** `DirtyTracker` propagates the expanded damage into the overlapping portion of the `kBackdropBlur` region so no stale blurred pixels remain

#### Scenario: Scratch validation and strip-mode parity for `kBackdropBlur`
- **WHEN** `EffectsScratch` is missing or too small for a visible `kBackdropBlur` tile
- **THEN** `Compositor` / `RenderToSurface` returns `RenderStatus::kScratchExhausted` before mutating pixels
- **WHEN** sufficient `EffectsScratch` is supplied in both `kPartialStrip` and `kDirectBuffer` modes (including with a round screen mask)
- **THEN** `Compositor` produces bit-identical output to `RenderToSurface`

### Requirement: Minimal build isolation and stack-frame compliance
Enabling `kBlitMesh` and `kBackdropBlur` under `MCUI_RENDER_EFFECTS` SHALL preserve zero impact on `MCUI_RENDER_EFFECTS=OFF` builds, zero undefined heap symbols in `libmcui_render.a`, and the per-function stack-frame budget (<= 1024 B) across all `src/render/` translation units.

#### Scenario: Release gates pass for both `headless` and `headless-all` matrices
- **WHEN** `python3 tools/check_gates.py` runs after adding `kBlitMesh` and `kBackdropBlur`
- **THEN** all 6 gates (`CMake build and CTest`, `Undefined heap symbols`, `C++ stack frames`, `L3 link-time GC and symbol hygiene`, `Python unit tests`, `Headless pixel verification`) report `PASS`

### Requirement: Cover Flow flagship headless example (`l1_cover_flow`)
The repository SHALL include an original MIT-licensed `examples/apps/l1_cover_flow/` example built with `BlitQuad` and `ProjectQuad3D` and a reversible Y-axis flip into a tracklist. It SHALL support full-screen landscape mode (`width >= height`) and a portrait iPod Classic mode (`height > width`) with an upper 4:3 framed LCD, lower interactive Click Wheel, default flat panel, and optional `MCUI_COVER_FLOW_SHELL_CHROME` rounded chassis.

#### Scenario: The carousel shows the tracklist after its open transition
- **WHEN** the demo opens the centered album
- **THEN** the center cover flips 180 degrees into a tall steel-blue-header tracklist while side covers part symmetrically. The carousel uses uniform procedural blue-gradient placeholder sleeves with a centered white beamed eighth-note, a shared projection, fading floor reflections, and baked 4-bit Inter Tight when available

#### Scenario: Headless Cover Flow renders with zero pixel mismatches
- **WHEN** `examples/platforms/headless` is built with `-DMCUI_EXAMPLE_APP=l1_cover_flow -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` and run with `--width 480 --height 320 --strip-rows 16 --frames 180 --verify-pixels --save-png <path> --json <path>`
- **THEN** the executable exits 0, reports `PIXEL_VERIFY: PASS` and `RESULT: PASS` with `pixel_mismatches == 0`, and writes a valid PNG image of the flipped tracklist state

#### Scenario: Portrait viewport renders flat panel by default and optional chassis chrome when enabled
- **WHEN** `l1_cover_flow` initializes on a portrait display (`height > width`, such as `720×1280`) with `MCUI_COVER_FLOW_SHELL_CHROME=OFF` (default on embedded Tab5 and headless)
- **THEN** it fills the full viewport with a flat solid Silver matte background with no simulated outer device rounded corners or chassis gradients, places the 4:3 framed Cover Flow LCD viewport with a black bezel in the upper region, centers a classic Silver Click Wheel (`MENU`, `▶▶|`, `▶‖`, `|◀◀`, and center Select button) in the lower region, and keeps steady-state Click Wheel pixels outside per-frame dirty updates while animating the LCD viewport
- **WHEN** `l1_cover_flow` is built with `MCUI_COVER_FLOW_SHELL_CHROME=ON` (default on desktop window hosts `sdl` / `sdl_gles`) in portrait mode
- **THEN** it renders a centered rounded iPod Classic Silver chassis with subtle vertical metallic shell gradient and inner edge shading over a clean window backdrop while keeping the static chassis and Click Wheel outside per-frame dirty updates during LCD animation

#### Scenario: Click Wheel touch gestures drive scrolling, tracklist flip, and play/pause
- **WHEN** a user drags circularly along the Click Wheel ring past the pan threshold in portrait mode
- **THEN** each 24-degree detent moves one album or track without firing a cardinal button tap
- **WHEN** a user touches the ring while browsing, reverses a ring scroll, pauses on the ring for at least 90 ms, or releases the ring after scrolling
- **THEN** the carousel discards queued motion on touch-down, reversal, pause, and release as appropriate, keeps the active ring-scroll target within two albums of the centered album, and settles close to the album visible at release
- **WHEN** a user taps the center Select button, `MENU`, `|◀◀`, `▶▶|`, or `▶‖` without triggering a ring scroll
- **THEN** Select toggles the tracklist flip (or toggles playback in tracklist mode), `MENU` closes an open tracklist, `|◀◀`/`▶▶|` step selection backward/forward, and `▶‖` toggles the status bar Play/Pause indicator, with visual press feedback on the active wheel region

#### Scenario: Headless portrait `720×1280` verification passes with zero pixel mismatches
- **WHEN** `examples/platforms/headless` runs `l1_cover_flow` with `--width 720 --height 1280 --strip-rows 16 --frames 180 --verify-pixels --save-png <path> --json <path>`
- **THEN** the executable exits 0 with `PIXEL_VERIFY: PASS`, `pixel_mismatches == 0`, and average per-frame dirty area confined to the upper LCD region after initial paint

#### Scenario: A constrained CPU host opts into shelf caching
- **WHEN** the app is built with `MCUI_COVER_FLOW_SHELF_CACHE=ON`, the default on Tab5
- **THEN** every side reflection remains visible wherever its sleeve is unoccluded during scrolling and flips. Moving meshes use nearest sampling and restore bilinear sampling when settled. The settled tracklist and settled side groups during flips use screen-space caches when their surfaces are available
- **WHEN** an optional cache allocation fails
- **THEN** the affected sleeves or card are drawn live and preserve their silhouettes and reflections
- **WHEN** the app is built with the shared default `MCUI_COVER_FLOW_SHELF_CACHE=OFF`
- **THEN** covers and reflections use the original two-pass bilinear rendering throughout motion and at rest

### Requirement: M5Stack Tab5 (ESP32-P4) host supports portrait `l1_cover_flow`
`examples/platforms/m5stack_tab5_esp32p4/` SHALL accept `MCUI_EXAMPLE_APP=l1_cover_flow` in native portrait orientation (`rotation = 0`, `720×1280`), enable capacitive touch input, supply `FrameArena` and optional `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_VECTOR` scratch buffers, and compile cleanly under ESP-IDF for `esp32p4`.

#### Scenario: Tab5 ESP-IDF build succeeds for `l1_cover_flow`
- **WHEN** `examples/platforms/m5stack_tab5_esp32p4/` is configured with `-DMCUI_EXAMPLE_APP=l1_cover_flow` and `CONFIG_MCUI_RENDER_EFFECTS=y` + `CONFIG_MCUI_RENDER_VECTOR=y` (via `sdkconfig.defaults.cover_flow` or `SDKCONFIG_DEFAULTS`)
- **THEN** `idf.py build` succeeds for `esp32p4` with zero warnings in MooncakeUI and example sources and wires touch input and render scratch buffers cleanly

### Requirement: Material 3 Expressive chat showcase (`l1_m3_chat`)
The repository SHALL include an original MIT-licensed `examples/apps/l1_m3_chat/` example showcasing Material 3 Expressive multi-speaker chat bubbles, asymmetric corner-to-tail morphing, multi-bubble same-sender fusion, spring-driven motion, and cached sprite-plus-primitive rendering across rectangular displays without modifying library APIs.

#### Scenario: Three-speaker expressive chat displays distinct styles, theme switching, and multi-bubble fusion
- **WHEN** `l1_m3_chat` runs its automatic three-speaker conversation (James, Me, and Aisha chatting about embedded UI, springs, and tiny screens)
- **THEN** it renders the themed backdrop, a top floating Material 3 Expressive theme-switcher pill with spring-morphed swatch buttons, circular left-side avatars, sender labels, and asymmetric pill/tail chat bubbles with distinct per-speaker fills, inks, and typography, smoothly morphing grouped inner corners and tails with Material 3 Expressive spring physics, gliding the sender avatar to the latest bubble in each group, switching all chat palette surfaces live when a theme swatch is tapped or cycled, and pausing automatic message arrival while the user scrolls away until resting back at the bottom

#### Scenario: Headless verification passes with zero pixel mismatches
- **WHEN** `examples/platforms/headless` is built with `-DMCUI_EXAMPLE_APP=l1_m3_chat -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` and run at `490×360` and `720×1280` with `--strip-rows 16 --frames 240 --verify-pixels`
- **THEN** both runs exit 0 with `PIXEL_VERIFY: PASS`, `RESULT: PASS`, and `pixel_mismatches == 0`

#### Scenario: Desktop SDL/GLES and Tab5 ESP32-P4 hosts build and run `l1_m3_chat`
- **WHEN** `l1_m3_chat` is built for `examples/platforms/sdl`, `examples/platforms/sdl_gles`, and `examples/platforms/m5stack_tab5_esp32p4`
- **THEN** all hosts compile cleanly with zero warnings in MooncakeUI and example sources, and Tab5 runs smoothly in native `720×1280` portrait with zero task watchdogs, panics, or underruns

### Requirement: Dynamic Island music capsule showcase (`l1_dynamic_island`)
The repository SHALL include an original MIT-licensed `examples/apps/l1_dynamic_island/` example showcasing a pure top Dynamic Island music player on a Light/Dark solid canvas with Idle, Compact, and Expanded states, unified continuous-corner spring morphing, liquid droplet collapse physics, matched-geometry artwork, BPM-rhythmic waveform transitions, and direct playback controls without modifying library APIs.

#### Scenario: Dynamic Island morphs smoothly across Idle, Compact, Expanded, track-switch, and Light/Dark states via authentic gestures
- **WHEN** `l1_dynamic_island` runs its autonomous choreography or responds to direct pointer/key gestures (touch-and-hold expand, live upward drag or tap-outside collapse, horizontal swipe Compact/Idle dismiss and restore, scrubber drag, transport/favorite/route taps, and Light/Dark theme toggle)
- **THEN** it renders solely the top `#000000` continuous-corner Dynamic Island (adding a crisp `1.25 pt` `#3A3A3E` keyline stroke in Dark mode) and the understated bottom-right theme toggle on a pure `#FFFFFF`/`#000000` canvas, smoothly morphs via underdamped springs with frame-0 touch anticipation and liquid droplet collapse pinch-and-rebound between Idle (`125.5×36.7`), Compact Music (`186.0×36.7` with leading `23×23` continuous-corner album cover and trailing 6-bar cover-tinted BPM-rhythmic waveform), and Expanded Music (`374.0×202.0` with `62×62` continuous-corner album cover, bold title/artist, 6-bar waveform, inline scrubber with tabular elapsed/remaining timestamps, solid rounded-tip favorite star, bold solid Previous/Play-Pause/Next icons, and audio output route button), cleanly scales and fades internal content during transitions, applies refined spring impulses and directional cover nudges on track switches, and uses albums from the shared Cover Flow iTunes catalog when online or deterministic procedural album art offline

#### Scenario: Headless verification passes with zero pixel mismatches
- **WHEN** `examples/platforms/headless` is built with `-DMCUI_EXAMPLE_APP=l1_dynamic_island -DMCUI_EXAMPLE_FETCH_ASSETS=OFF` and run at `480×320` and `720×1280` with `--strip-rows 16 --verify-pixels`
- **THEN** both runs exit 0 with `PIXEL_VERIFY: PASS`, `RESULT: PASS`, and `pixel_mismatches == 0`

#### Scenario: Desktop SDL/GLES and Tab5 ESP32-P4 hosts build and run `l1_dynamic_island`
- **WHEN** `l1_dynamic_island` is built for `examples/platforms/sdl`, `examples/platforms/sdl_gles`, and `examples/platforms/m5stack_tab5_esp32p4`
- **THEN** all hosts compile cleanly with zero warnings in MooncakeUI and example sources, and Tab5 runs smoothly in native `720×1280` portrait inside the stock 1 MiB app partition with touch enabled and zero task watchdogs, panics, or underruns
