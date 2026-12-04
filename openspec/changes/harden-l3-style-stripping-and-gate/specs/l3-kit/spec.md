# Delta Spec: `l3-kit`

## ADDED Requirements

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
