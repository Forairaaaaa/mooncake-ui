# Proposal: Expand `mcui::kit` (L3) Common Widgets and Settings Primitives

## Why

Real-world L3 apps such as `examples/apps/l3_settings/` currently hand-roll 250+ lines of boilerplate (`RowRule`, `ValueRow`, `SwitchRow`, `LevelRow`, `DrawHeader`, `DrawDialog`, `DestructiveColor`, `BackStyles`) because `mcui::kit` lacks semantic destructive/ghost button variants, inset dividers, non-interactive info rows, and common form/navigation/dialog primitives. Expanding L3 with a cohesive, lightweight set of standard widgets eliminates repetitive host code while preserving `mcui::kit`'s single-pass, zero-L2-leakage architecture.

## What Changes

- **Theme tokens**: Add `Theme::danger` and `Theme::on_danger` semantic destructive tokens to `DefaultDarkTheme` and `DefaultLightTheme`.
- **Existing widget enhancements (backward compatible)**:
  - `DividerProps`: add `inset_left` and `inset_right`.
  - `ButtonVariant` & `ButtonProps`: add `kDestructive`, `kGhost`, and optional leading `icon`.
  - `ListItemProps`: add `bool interactive = true` so read-only key/value rows render without disabled greying or hit/focus registration.
- **New L3 primitives & composite widgets**:
  - Primitives: `Checkbox`, `RadioItem`, `Stepper`, `Badge`, `PageIndicator` (with matching `StyleHooks` callbacks).
  - Settings/page composites: `SwitchItem`, `SliderItem`, `HeaderBar`, `AlertDialog` (with `StyleHooks::draw_switch_item` and clean `PageBuilder` composition).
- **Acceptance refactor**: Refactor `examples/apps/l3_settings/` to adopt the new L3 widgets and remove redundant hand-rolled helpers.
- **Documentation & tests**: Add unit tests in `tests/unit/test_kit.cc`, update `docs/api/kit.md` (+ `sync_skill_refs.py`) and `docs/L3_DEFAULT_THEME.md`.

## Non-Goals

- No multi-pass Flexbox/Grid layout engine in L3.
- No changes to L1 (`mcui::render`) or L2 (`mcui::core`) public headers or runtime behavior.
- No new heap allocations on L1/L2 hot paths or L3 per-frame widget drawing.
- No breaking changes to existing `PageBuilder`, `Theme`, `StyleHooks`, or widget struct aggregate initializers (all new fields are appended with backward-compatible defaults).

## Impact

- **Public API**: Additive C++20 APIs in `include/mooncake_ui/kit/{theme.h,style.h,builder.h}`.
- **Capabilities**: Extends `openspec/specs/l3-kit/spec.md` upon archive.
