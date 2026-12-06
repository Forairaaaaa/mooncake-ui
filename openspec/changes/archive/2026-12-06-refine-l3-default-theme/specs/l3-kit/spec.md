# l3-kit Delta Specification

## ADDED Requirements

### Requirement: Default L3 themes provide RGB565-calibrated monochrome tokens and refined control tones
`DefaultDarkTheme()` and `DefaultLightTheme()` SHALL provide bit-replicated RGB565-calibrated neutral monochrome palettes with clear canvas-to-surface elevation (`#000000`/`#181818` in dark mode and `#EFEFEF`/`#FFFFFF` in light mode), clean semantic danger colors, and refined control styling across `Button`, `Switch`, `Slider`, `SegmentedControl`, and `ProgressArc`.

#### Scenario: Neutral default tokens stay free of RGB565 bit-replicated color cast
- **WHEN** every neutral color token in `DefaultDarkTheme()` and `DefaultLightTheme()` (`bg`, `surface`, `surface_pressed`, `accent`, `accent_muted`, `border`, `focus_ring`, `text_primary`, `text_secondary`, `disabled`, `on_accent`, `on_danger`) is converted to RGB565 and expanded back to 8-bit channels via bit replication
- **THEN** red and blue channels match (`R == B`) and green stays within `|G - R| <= 2` (and exact `G == R` on `bg`, `surface`, `text_primary`, `accent`, `on_accent`, and `on_danger`)

#### Scenario: Widget default styles apply clean accent and resting outlines
- **WHEN** `PageBuilder` draws default `Button` (`kPrimary` pressed), `ProgressArc`, `Switch` (light off-state), `Slider` (light resting/dragging), and `SegmentedControl` (light active pill)
- **THEN** pressed `kPrimary` buttons interpolate `theme.accent` toward `theme.surface` instead of switching to `theme.text_secondary`, `ProgressArc` renders its active sweep in `theme.accent`, light off-state `Switch` thumbs and light active `SegmentedControl` pills draw borderless over their contrasting tracks, and light resting `Slider` thumbs outline with `theme.disabled` shifting to `theme.accent` while dragging

#### Scenario: `l3_settings` uses `DefaultDarkTheme()` and `DefaultLightTheme()` directly without dark-mode token patches
- **WHEN** `examples/apps/l3_settings` builds and renders in headless mode for both light and dark themes
- **THEN** it uses the default color tokens directly without overriding dark-mode `surface`, `border`, `text_secondary`, or `danger` tokens, and all unit tests and repository verification gates pass
