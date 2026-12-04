# Design: Expand `mcui::kit` (L3) Common Widgets and Settings Primitives

## 1. Files to Modify

- `include/mooncake_ui/kit/theme.h` & `src/kit/theme.cc` — Add `danger` and `on_danger` color tokens to `Theme` (appended after existing fields for aggregate-init compatibility).
- `include/mooncake_ui/kit/style.h` — Extend `DividerProps`, `ButtonVariant`/`ButtonProps`, `ListItemProps`; add Props/Result structs and `StyleHooks` pointers for `Checkbox`, `RadioItem`, `Stepper`, `Badge`, `PageIndicator`, `SwitchItem`, `SliderItem`, `HeaderBar`, `AlertDialog`.
- `include/mooncake_ui/kit/builder.h` — Declare new `PageBuilder` widget methods.
- `src/kit/builder.cc` — Implement widget layout/interaction routing (reusing L2 `UpdateClickable`, `UpdateToggleable`, `UpdateRange`, `PrepareInteraction`, and `AnimateProgress`; zero new L2 fields, zero heap allocations).
- `src/kit/default_styles.cc` — Implement default Studio Graphite / Studio Paper drawing for all new and enhanced widgets and register hooks in `DefaultStyles()`.
- `tests/unit/test_kit.cc` — Add unit tests covering all new Props, widgets, focus/pointer/binding edge cases, and `StyleHooks` overrides.
- `examples/apps/l3_settings/{app.cc,settings_style.h,settings_style.cc}` — Refactor to use `Divider` insets, `ButtonVariant::kGhost`/`kDestructive`, `ListItem(interactive=false)`, `SwitchItem`, `SliderItem`, `HeaderBar`, and `AlertDialog`.
- `docs/api/kit.md` + `skills/mooncake-ui/references/api/kit.md` (via `python3 tools/sync_skill_refs.py`) & `docs/L3_DEFAULT_THEME.md`.

## 2. Public C++20 Signatures & Data Structures

### Theme Tokens (`theme.h`)
Append to `Theme`:
```cpp
render::Color danger = render::Color::FromHex(0xd84040);
render::Color on_danger = render::Color::FromHex(0xf8f8f8);
```
`DefaultLightTheme()` sets `.danger = Color::FromHex(0xc83030)` and `.on_danger = Color::FromHex(0xf8f8f8)`.

### Enhanced Existing Props (`style.h`)
- `DividerProps`: append `int16_t inset_left = 0; int16_t inset_right = 0;`
- `ButtonVariant`: `kSecondary = 0, kPrimary = 1, kDestructive = 2, kGhost = 3`
- `ButtonProps`: append `const render::AlphaMaskAsset* icon = nullptr;`
- `ListItemProps`: append `bool interactive = true;`

### New Widget Props, Results & Builder Methods (`style.h`, `builder.h`)

```cpp
struct CheckboxProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* label = nullptr;
  core::Binding<bool> value{};
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct RadioItemProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* title = "";
  const char* subtitle = nullptr;
  core::Binding<int> selected{};
  int value = 0;
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
};

struct RadioResult {
  bool selected = false;
  bool changed = false;
  bool pressed = false;
  bool focused = false;
};

struct StepperProps {
  core::WidgetId id = core::kInvalidWidgetId;
  core::Binding<float> value{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 1.0f;
  const char* value_text = nullptr;
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
};

enum class BadgeVariant : uint8_t {
  kNeutral = 0,
  kAccent = 1,
  kDanger = 2,
};

struct BadgeProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* text = "";
  BadgeVariant variant = BadgeVariant::kNeutral;
  int16_t width = 0;
  int16_t height = 0;
};

struct PageIndicatorProps {
  core::WidgetId id = core::kInvalidWidgetId;
  int count = 0;
  int current = 0;
  int16_t dot_size = 6;
  int16_t gap = 6;
  int16_t width = 0;
  int16_t height = 0;
};

struct SwitchItemProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* title = "";
  const char* subtitle = nullptr;
  const render::AlphaMaskAsset* icon = nullptr;
  core::Binding<bool> value{};
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct SliderItemProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* label = "";
  const char* value_text = nullptr;
  core::Binding<float> value{};
  float min_value = 0.0f;
  float max_value = 100.0f;
  float step = 0.0f;
  bool enabled = true;
  int16_t width = 0;
  int16_t height = 0;
  MotionMode motion = MotionMode::kInherit;
};

struct HeaderBarProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* title = "";
  const char* back_label = nullptr;
  const render::AlphaMaskAsset* back_icon = nullptr;
  bool show_back = true;
  bool center_title = false;
  const char* action_label = nullptr;
  const render::AlphaMaskAsset* action_icon = nullptr;
  int16_t width = 0;
  int16_t height = 0;
};

struct HeaderBarResult {
  bool back_clicked = false;
  bool action_clicked = false;
};

struct AlertDialogProps {
  core::WidgetId id = core::kInvalidWidgetId;
  const char* title = "";
  const char* message = nullptr;
  const char* cancel_label = "Cancel";
  const char* confirm_label = "OK";
  ButtonVariant confirm_variant = ButtonVariant::kPrimary;
  int16_t width = 0;
  int16_t height = 0;
};

struct AlertDialogResult {
  bool cancelled = false;
  bool confirmed = false;
};
```

`PageBuilder` methods:
- `core::ToggleableResult Checkbox(const CheckboxProps& props);`
- `RadioResult RadioItem(const RadioItemProps& props);`
- `core::RangeResult Stepper(const StepperProps& props);`
- `render::Rect Badge(const BadgeProps& props);`
- `render::Rect PageIndicator(const PageIndicatorProps& props);`
- `core::ToggleableResult SwitchItem(const SwitchItemProps& props);`
- `core::RangeResult SliderItem(const SliderItemProps& props);`
- `HeaderBarResult HeaderBar(const HeaderBarProps& props);`
- `AlertDialogResult AlertDialog(const AlertDialogProps& props);`

### StyleHooks Additions (`style.h`)
Append to `StyleHooks` (preserving existing field order):
- `draw_checkbox`
- `draw_radio_item`
- `draw_stepper`
- `draw_badge`
- `draw_page_indicator`
- `draw_switch_item`

(`SliderItem`, `HeaderBar`, and `AlertDialog` compose existing styled primitives `Card`, `Label`, `Button`, `Slider` so they automatically inherit `Theme` and existing `StyleHooks` overrides.)

## 3. Invariants & Edge Cases

- **Zero heap / zero L2 leakage**: All new widgets use only `UiStateStore` slots (existing `press`/`spring`/`range` fields) and stack buffers (e.g., `char buf[24]` for `Stepper` default numeric formatting). `libmcui_render.a` and `libmcui_core.a` remain untouched with 0 undefined heap symbols.
- **Measurement pre-pass (`measuring_`)**: All new widgets honor `measuring_` (tracking focused child rect, skipping hit/draw/binding mutations during `ScrollView` immediate-focus-reveal measurement).
- **Binding safety**: `Checkbox`, `RadioItem`, `Stepper`, `SwitchItem`, and `SliderItem` all read back post-write values via `Binding::SetAndRead` (or `UpdateToggleable`/`UpdateRange`) so read-only or clamping bindings never report false `changed` edges.
- **Stepper zones**: Left third (clamped to `min(rect.height, rect.width / 3)`) is `-`, right third is `+`, center displays `value_text` or formatted value. Guard `step <= 0` by falling back to `1.0f` (or `0.0f` no-op if `min_value >= max_value`).
- **AlertDialog compact fallback**: When dialog height is too short for both message and buttons, omit message text gracefully so cancel/confirm buttons remain clickable.
