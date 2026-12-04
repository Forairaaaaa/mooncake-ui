# Tasks: Expand `mcui::kit` (L3) Common Widgets and Settings Primitives

## 1. Theme & Existing Widget Enhancements
- [ ] Add `Theme::danger` and `Theme::on_danger` to `include/mooncake_ui/kit/theme.h` and `src/kit/theme.cc`.
- [ ] Extend `DividerProps` (`inset_left`, `inset_right`), `ButtonVariant` (`kDestructive`, `kGhost`), `ButtonProps` (`icon`), and `ListItemProps` (`interactive`) in `include/mooncake_ui/kit/style.h`, `src/kit/builder.cc`, and `src/kit/default_styles.cc`.

## 2. New L3 Primitives & Composite Widgets
- [ ] Declare new Props/Result structs, `StyleHooks` callbacks (`draw_checkbox`, `draw_radio_item`, `draw_stepper`, `draw_badge`, `draw_page_indicator`, `draw_switch_item`), and `PageBuilder` methods in `include/mooncake_ui/kit/{style.h,builder.h}`.
- [ ] Implement `Checkbox`, `RadioItem`, `Stepper`, `Badge`, `PageIndicator`, `SwitchItem`, `SliderItem`, `HeaderBar`, and `AlertDialog` in `src/kit/builder.cc` and `src/kit/default_styles.cc` (honoring `measuring_`, `min_z_layer`, `Binding::SetAndRead`, and zero-heap constraints).

## 3. Refactor `l3_settings` Example
- [ ] Refactor `examples/apps/l3_settings/{app.cc,settings_style.h,settings_style.cc}` to replace hand-rolled `RowRule`, `ValueRow`, `SwitchRow`, `LevelRow`, `DrawHeader`, `DrawDialog`, `DestructiveColor`, and `BackStyles` with the new L3 widgets while preserving layout and behavior on both rectangular and round displays.

## 4. Unit Tests & Documentation
- [ ] Add comprehensive unit tests in `tests/unit/test_kit.cc` covering all new/enhanced widgets, binding clamping/read-only cases, focus/key/encoder interaction, `measuring_` pre-pass, and `StyleHooks` overrides.
- [ ] Update `docs/api/kit.md`, sync `skills/mooncake-ui/references/api/kit.md` via `python3 tools/sync_skill_refs.py`, and update `docs/L3_DEFAULT_THEME.md`.

## 5. Verification
- [ ] Run zero-warning `headless` and `headless-all` builds + `ctest`.
- [ ] Build `examples/platforms/headless` with `-DMCUI_EXAMPLE_APP=l3_settings` (zero warnings) and run headless smoke rendering for both rectangular and `--round` layouts.
- [ ] Run `python3 tools/sync_skill_refs.py --check`, `python3 tools/check_gates.py`, and `git diff --check`.
