# l1-render Delta Specification

## ADDED Requirements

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
