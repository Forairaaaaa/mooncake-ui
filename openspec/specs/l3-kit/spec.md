# l3-kit Specification

## Purpose

Defines L3 (`mcui::kit`) widget safety and interaction invariants for `KitStateStore` callbacks, `ScrollView` drag and inertia handling, and control binding edges.

## Requirements

### Requirement: Roller and NumberFlow do not use freed KitStateStore entries after callbacks
`PageBuilder::Roller` and `PageBuilder::NumberFlow` SHALL NOT read or write a `KitStateStore`-managed state pointer after invoking user-supplied synchronous callbacks (`props.selected.Set` or `styles_.draw_number_flow`) without re-validating or finishing state access beforehand.

#### Scenario: Roller setter clears KitStateStore during CommitTarget
- **WHEN** a `KitStateStore`-managed `Roller` changes selection and its `props.selected` setter clears or replaces entries in `KitStateStore`
- **THEN** no read or write occurs on the freed `RollerState` pointer and ASan/UBSan reports zero errors

#### Scenario: Custom draw_number_flow hook clears KitStateStore
- **WHEN** a `KitStateStore`-managed `NumberFlow` invokes a custom `styles_.draw_number_flow` hook that clears `KitStateStore`
- **THEN** `PageBuilder::NumberFlow` returns the pre-draw `animating` state without dereferencing the freed `NumberFlowState` pointer

### Requirement: SegmentedControl respects binding write failure and clamping
`PageBuilder::SegmentedControl` SHALL check the return value of `props.selected.Set(next)` and determine final `selected` and `changed` from the post-write value read back from the binding.

#### Scenario: Read-only or clamping SegmentedControl binding
- **WHEN** the user taps or steps to another segment on a read-only `SegmentedControl` binding or a binding whose setter clamps the index back to the previous value
- **THEN** `SegmentedControlResult::changed` is `false` and `SegmentedControlResult::selected` matches the actual binding value

### Requirement: Slider receives a cancelled edge when PointerDown hits another widget
`PageBuilder::PrepareInteraction` SHALL cancel an active pointer press on a widget when a new `kPointerDown` is rejected by `AcceptsPointer`, propagating `cancelled == true` to `Slider` instead of leaving stale dragging state.

#### Scenario: Active Slider drag interrupted by PointerDown on another widget
- **WHEN** `Slider` A is actively dragging and a new `kPointerDown` hits widget B
- **THEN** `Slider` A clears its pointer press, reports `cancelled == true` on that frame, and does not report `committed == true` when widget B later receives `kPointerUp`

### Requirement: ScrollView drag delta, fling inertia, and nested ownership are deterministic
`ScrollView` SHALL apply the exact displacement once when `kDragStart` and `kDragMove` arrive for the same threshold-crossing move, SHALL NOT zero out touch fling velocity when focus reveal requires no scroll adjustment, and SHALL prevent a child `ScrollView` from starting a drag when an ancestor `ScrollView` already owns the pointer.

#### Scenario: Threshold-crossing move emitting both kDragStart and kDragMove
- **WHEN** a pointer crosses the drag threshold by 10 px and the host dispatches both `kDragStart` and `kDragMove` from `GestureRecognizer`
- **THEN** `ScrollView` scrolls by 10 px (not 20 px), matching the displacement when only a single gesture slot is used

#### Scenario: Touch fling release inside ScrollView with a focused child
- **WHEN** a `ScrollView` contains a focused child and the user finishes a touch fling (`kDragEnd` with non-zero velocity)
- **THEN** `ScrollView` preserves the fling release velocity instead of calling `EndDrag(0.0f)`

#### Scenario: Nested same-axis ScrollViews dragged in overlapping region
- **WHEN** a vertical child `ScrollView` sits inside a vertical parent `ScrollView` and the user drags inside the child
- **THEN** only one `ScrollView` owns the drag session (when the parent already consumes the pointer, the child does not start dragging)

### Requirement: Roller external model updates take precedence over same-frame input
When `Roller`'s bound `selected` value changes externally (`state->last_selected != result.selected`), `PageBuilder::Roller` SHALL adopt the external value and skip writable gesture and encoder/key step mutations for that frame.

#### Scenario: External selection change coincides with encoder step on focused Roller
- **WHEN** the host updates the `Roller`'s bound selection externally and an encoder delta arrives on the same frame
- **THEN** `Roller` adopts the external selection and does not overwrite it via `UpdateStep` or `UpdateGesture` in that frame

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

### Requirement: L3 default widget styles are independently link-time strippable
Each `PageBuilder` widget method SHALL reference only its own default draw routine rather than routing through a monolithic `StyleHooks` function-pointer table, so linkers with section garbage collection (`-ffunction-sections -fdata-sections` with `--gc-sections` or `-dead_strip`) strip all uncalled default widget draw functions.

#### Scenario: Minimal L3 application strips uncalled default widget draw functions
- **WHEN** an executable links `mcui::kit` with section garbage collection enabled and calls only `PageBuilder::Label` and `PageBuilder::Button`
- **THEN** the linked binary SHALL NOT retain uncalled default draw symbols (`DrawCheckbox`, `DrawRadioItem`, `DrawStepper`, `DrawBadge`, `DrawPageIndicator`, `DrawSwitchItem`, `DrawSegmented`, `DrawSlider`, `DrawImage`, `DrawProgressArc`, `DrawBackdrop`, `DrawRoller`, `DrawNumberFlow`) and SHALL NOT contain a monolithic `DefaultStyles` symbol table.

#### Scenario: Custom StyleHooks overrides continue to take precedence over default draw routines
- **WHEN** a caller supplies a non-null `StyleHooks` callback (either in `PageContext::styles` or via `PageBuilder::WithStyles`)
- **THEN** `PageBuilder` SHALL invoke the custom callback with `styles.user_data`, and SHALL fall back to the widget's direct internal default draw routine with `&diagnostics_` when the callback is `nullptr`.

### Requirement: L3 Stepper default numeric formatting has zero stdio dependency
`DrawStepper` SHALL format `state.value` when `props.value_text == nullptr` without calling `snprintf`, `vsnprintf`, `sprintf`, `printf`, or other `stdio` formatting routines, using only bounded stack storage under `-fno-exceptions -fno-rtti`.

#### Scenario: Stepper formats common and edge numeric values deterministically without stdio
- **WHEN** `PageBuilder::Stepper` renders with `props.value_text == nullptr` for `0.0f`, `-0.0f`, positive/negative integers, fractional values with trailing zeros, large/small magnitudes, or non-finite values (`NaN`, `+Inf`, `-Inf`)
- **THEN** it formats `-0.0f` as `"0"`, non-finite values as `"--"`, trims redundant trailing fractional zeros and trailing decimal points, terminates the output within a fixed 24-byte stack buffer, preserves existing TTF lifetime safety (`FrameArena` check), and leaves `libmcui_kit.a` with zero undefined `snprintf`/`vsnprintf`/`sprintf`/`printf` symbols.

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
