# Proposal: iOS Music Dynamic Island Example (`l1_dynamic_island`)

## Why

MooncakeUI already demonstrates perspective 2.5D rendering (`l1_cover_flow`) and Material 3 Expressive chat bubbles (`l1_m3_chat`) across desktop, headless, and M5Stack Tab5 (ESP32-P4). Adding a faithful **Dynamic Island Music** example (`examples/apps/l1_dynamic_island/`) showcases Apple Fluid Interfaces spring physics — frame-0 touch anticipation, unified continuous-corner (`n = 2.05 → 2.50`) pill-to-card morphing, real iOS liquid droplet collapse pinch-and-rebound, matched-geometry album art and BPM-rhythmic 6-bar waveform transitions, and authentic gesture-driven state switching — on a pure Light/Dark solid canvas using only base L1 (`mcui::render`) and L2 (`mcui::core`) with zero library API changes.

## What Changes

- Add an original MIT-licensed `examples/apps/l1_dynamic_island/` example (`CMakeLists.txt`, `prepare_assets.py`, `app.cc`) focused purely on the top **Music Dynamic Island** on a clean Light (`#FFFFFF`) / Dark (`#000000`) canvas with an understated bottom-right theme toggle button (no simulated status bar, no bottom control dock, no drop shadow, and no fake camera lens dot):
  - **Three authentic states** calibrated to an iPhone 17 Pro (`402 pt` logical reference width, `kTop = 14 pt`):
    - **Idle** (`125.5×36.7 pt`): pure `#000000` continuous-corner capsule (with subtle `1.25 pt` `#3A3A3E` continuous-corner keyline in Dark mode).
    - **Compact Music** (`186.0×36.7 pt`): leading `23×23 pt` continuous-corner album cover + trailing 6-bar cover-tinted BPM-rhythmic audio waveform.
    - **Expanded Music** (`374.0×202.0 pt`, continuous corner reach `57.0 pt`): `62×62 pt` continuous-corner album cover, vertically centered bold title + artist, 6-bar BPM-rhythmic waveform, inline elapsed/remaining tabular timestamps flanking a plump `7 pt` (thickens to `10.5 pt` on drag) interactive scrubber, solid rounded-tip Favorite star, bold solid Previous / Play-Pause / Next transport icons, and AirPlay-style audio route toggle.
  - **Authentic iOS Dynamic Island gestures & Fluid Interfaces physics**:
    - Frame-0 symmetric touch-down anticipation swell on the Compact capsule.
    - Strictly authentic iOS gestures: touch-and-hold (`>= 220 ms`) on Compact expands live into Expanded (quick tap gives a subtle micro-breath without expanding); horizontal swipe across Compact ↔ Idle dismisses/restores the music activity; live upward drag compression or tap outside on Expanded commits a liquid droplet collapse (width pinches inward with top suction before rebounding into Compact).
    - Underdamped spring physics (`w/h/top/corner`) with proportional inner layout scaling, wide overlapping content crossfades, and refined micro-breath impulse + directional cover nudge on track switches.
  - **Shared Cover Flow album catalog**: Reuses 8 iconic albums from `l1_cover_flow`'s build-time iTunes Lookup catalog (`112×112` RGB565 covers, never committed to the repo, with deterministic procedural covers offline), automatically extracting a cohesive perceptual cover-sampled accent tint per album.
- Wire `l1_dynamic_island` into `headless`, `sdl`, `sdl_gles`, and `m5stack_tab5_esp32p4` (touch enabled, stock `sdkconfig.defaults`, fits inside the default 1 MiB app partition) and update example READMEs.

## Capabilities

### Modified Capabilities
- `l1-render`: Adds the `Dynamic Island music capsule showcase (l1_dynamic_island)` requirement covering Idle/Compact/Expanded states, continuous-corner spring morphing, Fluid Interfaces gestures, Light/Dark theme switching, headless verification, and multi-host builds.

## Impact

- **Library APIs (`include/`, `src/`, `backends/`)**: Zero changes. Base `mcui::render` + `mcui::core` only (`MCUI_RENDER_EFFECTS=OFF`, `MCUI_RENDER_VECTOR=OFF`).
- **Examples & Platforms**: `examples/apps/l1_dynamic_island/` plus supported-app wiring and README updates across `headless`, `sdl`, `sdl_gles`, and `m5stack_tab5_esp32p4`.
