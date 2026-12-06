# l1-render Delta Specification

## ADDED Requirements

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
