# Tasks: Refine L3 Default Monochrome Theme (`DefaultDarkTheme` & `DefaultLightTheme`)

- [x] 1. Update `include/mooncake_ui/kit/theme.h` and `src/kit/theme.cc` with bit-replicated RGB565 zero-cast monochrome tokens for `DefaultDarkTheme()` and `DefaultLightTheme()`.
- [x] 2. Refine default widget styling in `src/kit/default_styles.cc` (`DrawButton` primary pressed interpolation, `DrawProgressArc` accent foreground, borderless light `Switch` off-thumb and `SegmentedControl` active pill, subtle light `Slider` resting thumb rim).
- [x] 3. Remove dark-mode color patch overrides in `examples/apps/l3_settings/app.cc` so `l3_settings` showcases `DefaultDarkTheme()` and `DefaultLightTheme()` directly.
- [x] 4. Update `docs/L3_DEFAULT_THEME.md`, `tests/unit/test_kit_widgets.cc`, and `tests/unit/test_kit_stateful.cc` to reflect the calibrated RGB565 tokens, bit-replicated neutrality checks, and refined widget draw behavior.
- [x] 5. Render headless `l3_settings` (Light & Dark, rectangular & round) and an all-widget L3 verification preview, visually review the PNGs, and pass `openspec validate --all --strict` and `CXXFLAGS=-Werror python3 tools/check_gates.py` (6/6).
