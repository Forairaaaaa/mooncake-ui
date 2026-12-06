# Proposal: Refine L3 Default Monochrome Theme (`DefaultDarkTheme` & `DefaultLightTheme`)

## Why

The existing L3 default palettes (`Studio Graphite` and `Studio Paper`) look muddy and flat on real embedded RGB565 panels for three concrete reasons:

1. **RGB565 bit-replicated magenta cast on light grays**: Selecting multiples of 8 (`#F0F0F0`, `#F8F8F8`, `#E8E8E8`, `#E0E0E0`) sets `G6 = 2 * R5` in the upper range (`r5 >= 20`), which expands via bit replication to `G = R - 4` (`#F7F3F7`, `#FFFBFF`, `#EFEBEF`, `#E7E3E7`), introducing a visible pinkish-dirty cast across light surfaces and dark bright text.
2. **Insufficient canvas-to-surface elevation**: Both Light (`#F0F0F0` vs `#F8F8F8`) and Dark (`#101010` vs `#181818`) separate `bg` and `surface` by only one RGB565 step (`1.07:1`), flattening card hierarchy and forcing `l3_settings` to patch six dark-mode tokens locally.
3. **Muted widget-level styling**: Primary buttons turn flat gray (`text_secondary`) when pressed, `ProgressArc` uses dull `text_secondary` instead of `accent`, light `Switch` off-thumbs and `SegmentedControl` active pills carry muddy 1px borders, light `Slider` knobs carry a heavy `text_secondary` rim, and `danger` reds (`#D84040` / `#C83030`) look dark and muddy.

## What Changes

- Preserve the restrained monochrome brand-neutral philosophy while recalibrating `DefaultDarkTheme()` and `DefaultLightTheme()` to **bit-replicated RGB565 zero-cast neutrals** (`|G - R| <= 2`, and `0` on primary surfaces) with clean elevation (`#000000` / `#181818` in Dark, `#EFEFEF` / `#FFFFFF` in Light) and crisp modern danger reds (`#EF4444` Dark, `#DC2626` Light, `#FFFFFF` on_danger).
- Refine default widget styling in `src/kit/default_styles.cc`:
  - `DrawButton` (`kPrimary` pressed): interpolate `accent` smoothly toward `surface` (`0.22f`) instead of snapping to `text_secondary`.
  - `DrawProgressArc`: draw the active foreground arc in `theme.accent` (matching `ProgressBar`).
  - `DrawSwitch`: omit the muddy 1px border on light-mode off-state thumbs (pure `#FFFFFF` thumb over clean `#D6D6D6` track).
  - `DrawSlider`: use subtle `theme.disabled` for the light-mode resting thumb outline (shifting to `theme.accent` while dragging) instead of heavy `theme.text_secondary`.
  - `DrawSegmented`: omit the redundant 1px border on the light-mode floating white active pill over the `#E7E7E7` track.
- Remove the dark-mode theme patch overrides from `examples/apps/l3_settings/app.cc` so `l3_settings` uses `DefaultDarkTheme()` / `DefaultLightTheme()` directly.
- Update `docs/L3_DEFAULT_THEME.md`, `tests/unit/test_kit_widgets.cc`, and `tests/unit/test_kit_stateful.cc` to match the calibrated tokens and verify bit-replicated RGB565 neutrality and contrast floors.

## Capabilities

### Modified Capabilities
- `l3-kit`: Adds requirement for bit-replicated RGB565 zero-cast monochrome default themes and clean widget accent/surface styling.

## Impact

- **Public API signatures**: Zero breaking changes (`Theme` fields and `DefaultDarkTheme()`/`DefaultLightTheme()` signatures unchanged).
- **Library files**: `include/mooncake_ui/kit/theme.h`, `src/kit/theme.cc`, `src/kit/default_styles.cc`.
- **Examples, Tests & Docs**: `examples/apps/l3_settings/app.cc`, `tests/unit/test_kit_widgets.cc`, `tests/unit/test_kit_stateful.cc`, `docs/L3_DEFAULT_THEME.md`.
