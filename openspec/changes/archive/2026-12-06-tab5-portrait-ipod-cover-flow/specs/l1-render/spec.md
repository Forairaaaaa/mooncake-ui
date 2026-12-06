# l1-render Delta Specification

## MODIFIED Requirements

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

## ADDED Requirements

### Requirement: M5Stack Tab5 (ESP32-P4) host supports portrait `l1_cover_flow`
`examples/platforms/m5stack_tab5_esp32p4/` SHALL accept `MCUI_EXAMPLE_APP=l1_cover_flow` in native portrait orientation (`rotation = 0`, `720×1280`), enable capacitive touch input, supply `FrameArena` and optional `MCUI_RENDER_EFFECTS` / `MCUI_RENDER_VECTOR` scratch buffers, and compile cleanly under ESP-IDF for `esp32p4`.

#### Scenario: Tab5 ESP-IDF build succeeds for `l1_cover_flow`
- **WHEN** `examples/platforms/m5stack_tab5_esp32p4/` is configured with `-DMCUI_EXAMPLE_APP=l1_cover_flow` and `CONFIG_MCUI_RENDER_EFFECTS=y` + `CONFIG_MCUI_RENDER_VECTOR=y` (via `sdkconfig.defaults.cover_flow` or `SDKCONFIG_DEFAULTS`)
- **THEN** `idf.py build` succeeds for `esp32p4` with zero warnings in MooncakeUI and example sources and wires touch input and render scratch buffers cleanly
