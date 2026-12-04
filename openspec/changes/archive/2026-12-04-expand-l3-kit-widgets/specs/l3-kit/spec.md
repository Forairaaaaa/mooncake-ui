# Delta Spec: `l3-kit`

## ADDED Requirements

### Requirement: Theme provides semantic danger tokens and Button supports ghost, destructive, and icon options
`Theme` SHALL provide `danger` and `on_danger` color tokens in both `DefaultDarkTheme()` and `DefaultLightTheme()`. `ButtonVariant` SHALL include `kDestructive` and `kGhost`, and `ButtonProps` SHALL support an optional leading `icon` (`const render::AlphaMaskAsset*`).

#### Scenario: Destructive and ghost buttons render with theme tokens
- **WHEN** `PageBuilder::Button` is called with `ButtonVariant::kDestructive` or `ButtonVariant::kGhost`
- **THEN** `kDestructive` fills with `theme.danger` (using `theme.on_danger` for foreground text/icon) and `kGhost` renders with no resting border/background while highlighting with `theme.surface_pressed` when pressed.

#### Scenario: Button with optional icon and label
- **WHEN** `PageBuilder::Button` is called with a valid `props.icon`
- **THEN** the default button style renders the icon alongside the label (or centered alone when `label` is empty) within button padding without clipping outside the button rect.

### Requirement: Divider supports horizontal insets and ListItem supports non-interactive info rows
`DividerProps` SHALL support `inset_left` and `inset_right` horizontal insets, and `ListItemProps` SHALL support `bool interactive = true`.

#### Scenario: Divider respects left and right insets safely
- **WHEN** `PageBuilder::Divider` is called with positive `inset_left` and/or `inset_right`
- **THEN** the drawn rule starts at `rect.x + inset_left` and ends at `rect.Right() - inset_right`, and emits no fill command without underflow when `inset_left + inset_right >= rect.width`.

#### Scenario: Non-interactive ListItem renders as a read-only row without disabled greying
- **WHEN** `PageBuilder::ListItem` is called with `interactive = false` and `enabled = true`
- **THEN** it renders with normal `text_primary`/`text_secondary` colors (not `theme.disabled`), registers no hit target or focusable entry, and returns a default `ClickableResult{}`.

### Requirement: Checkbox and RadioItem provide single-pass boolean and single-choice selection
`PageBuilder` SHALL provide `Checkbox(const CheckboxProps&)` returning `core::ToggleableResult` and `RadioItem(const RadioItemProps&)` returning `RadioResult`, both supporting touch/pointer, key/encoder focus activation, and read-only/clamping bindings.

#### Scenario: Checkbox toggles bound boolean and honors read-only binding
- **WHEN** a user taps or activates a focused `Checkbox`
- **THEN** it updates `props.value` via `Binding<bool>` and reports `changed == true` only when the post-write value differs from the pre-write value.

#### Scenario: RadioItem selects its target value and reflects bound state
- **WHEN** a user taps or activates a focused `RadioItem` with `props.value = 2` while `props.selected` is `0`
- **THEN** `props.selected` is updated to `2`, `RadioResult::selected` is `true`, and `RadioResult::changed` is `true` only if the post-write bound value changed; tapping an already-selected `RadioItem` reports `changed == false`.

### Requirement: Stepper provides discrete numeric adjustment via touch, keys, and encoder
`PageBuilder` SHALL provide `Stepper(const StepperProps&)` returning `core::RangeResult` with decrement (`-`) and increment (`+`) zones and a centered value readout.

#### Scenario: Stepper increments and decrements within clamped range
- **WHEN** the user taps the right (`+`) or left (`-`) zone of `Stepper`, or sends directional key/encoder input while focused
- **THEN** `Stepper` adjusts `props.value` by `props.step` (default `1.0f`), clamps to `[min_value, max_value]`, reads back the post-write value from `Binding<float>`, and reports `changed == true` only when the bound value actually changed.

### Requirement: Badge and PageIndicator provide lightweight status and pagination visuals
`PageBuilder` SHALL provide `Badge(const BadgeProps&)` and `PageIndicator(const PageIndicatorProps&)` returning their allocated `render::Rect`, with matching `StyleHooks` draw overrides.

#### Scenario: Badge auto-sizes to text when width is omitted
- **WHEN** `PageBuilder::Badge` is called with `width = 0` and non-empty `text`
- **THEN** it allocates a compact pill width derived from measured caption text plus horizontal padding and renders with the selected `BadgeVariant` (`kNeutral`, `kAccent`, `kDanger`).

#### Scenario: PageIndicator highlights the active page within bounds
- **WHEN** `PageBuilder::PageIndicator` is called with `count > 0` and `current` in `[0, count - 1]`
- **THEN** it renders `count` indicators with the active index distinguished in `theme.accent` (elongated pill) and inactive indices in `theme.accent_muted`, and emits no draw commands when `count <= 0`.

### Requirement: Composite settings and page widgets reduce host boilerplate
`PageBuilder` SHALL provide `SwitchItem`, `SliderItem`, `HeaderBar`, and `AlertDialog` with full touch and focus support.

#### Scenario: SwitchItem toggles on full-row activation with unified WidgetId
- **WHEN** the user taps anywhere on a `SwitchItem` row or presses Select while it is focused
- **THEN** `SwitchItem` toggles its `Binding<bool>` through a single `WidgetId` and renders icon, title, optional subtitle, and right-aligned animated switch state.

#### Scenario: SliderItem pairs label, value text, and interactive Slider
- **WHEN** `PageBuilder::SliderItem` is rendered with `label`, optional `value_text`, and `Binding<float>`
- **THEN** it renders the header text above an interactive `Slider` bound to `props.value` and returns the `Slider`'s `core::RangeResult`.

#### Scenario: HeaderBar dispatches back and optional trailing action clicks
- **WHEN** the user clicks the back button or optional action button in `PageBuilder::HeaderBar`
- **THEN** `HeaderBarResult::back_clicked` or `HeaderBarResult::action_clicked` is `true` for that frame, and `center_title = true` centers the title across the bar width.

#### Scenario: AlertDialog renders modal card and dispatches cancel or confirm
- **WHEN** `PageBuilder::AlertDialog` is rendered inside a modal viewport
- **THEN** it renders a `Card` with title, optional wrapped message, and cancel/confirm buttons (supporting `ButtonVariant::kDestructive` on confirm) and reports `cancelled` or `confirmed` in `AlertDialogResult`.

### Requirement: `l3_settings` example adopts the new L3 widgets without regressions
`examples/apps/l3_settings/` SHALL be refactored to use the new built-in L3 widgets (`Divider` insets, `ButtonVariant::kGhost`/`kDestructive`, non-interactive `ListItem`, `SwitchItem`, `SliderItem`, `HeaderBar`, `AlertDialog`), removing redundant local helper implementations while passing all headless tests and gates.

#### Scenario: Refactored `l3_settings` builds cleanly and passes host verification
- **WHEN** `examples/platforms/headless` is built with `-DMCUI_EXAMPLE_APP=l3_settings` and repository verification gates run
- **THEN** the build produces zero warnings and all unit tests and `tools/check_gates.py` checks pass.
