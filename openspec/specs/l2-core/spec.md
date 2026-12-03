# l2-core Specification

## Purpose

Defines L2 (`mcui::core`) headless interaction invariants for `Observable`/`Binding` lifetime safety, gesture and clickable filtering, and spring convergence.

## Requirements

### Requirement: Write-and-read on Observable bindings survives observer self-destruction
`UpdateToggleable` and `UpdateRange` SHALL NOT dereference a destroyed `Observable<T>` after `Binding<T>` notifies observers, while continuing to read back clamped or modified values when the publisher remains alive.

#### Scenario: Observer destroys Observable during UpdateToggleable or UpdateRange
- **WHEN** `UpdateToggleable` or `UpdateRange` writes through `Binding<T>::FromObservable(obs)` and an observer callback destroys `obs`
- **THEN** no read occurs against the destroyed `obs`, ASan/UBSan reports zero errors, and the returned result reflects the committed value cleanly

#### Scenario: Live observer or custom setter clamps written value
- **WHEN** `UpdateToggleable` or `UpdateRange` writes through a live `Observable` (whose observer modifies the value) or a clamping `FromCallbacks` binding
- **THEN** the returned result reflects the post-write value read back from the live binding and `changed` reflects whether it differs from the prior value

### Requirement: Tap recognition rejects long-distance pointer releases without intermediate moves
`GestureRecognizer::ProcessPointer` SHALL NOT emit `GestureType::kTap` on `kPointerUp` when the displacement between `start_pos` and `pos` meets or exceeds `drag_threshold_px`, and `UpdateClickable` SHALL require `gesture->start_pos` to be within `config.bounds` before accepting a `kTap`.

#### Scenario: Pointer down at A and up at distant B without PointerMove
- **WHEN** `kPointerDown` occurs at widget A and `kPointerUp` occurs at widget B at distance `>= drag_threshold_px` with no intervening `kPointerMove`
- **THEN** `GestureRecognizer` does not emit `kTap` and widget B does not receive a click

#### Scenario: Synthetic kTap with start_pos outside bounds
- **WHEN** `UpdateClickable` receives a `GestureType::kTap` whose `pos` is inside `config.bounds` but `start_pos` is outside `config.bounds`
- **THEN** `UpdateClickable` does not report `clicked == true`

### Requirement: Drag start and pointer exit cancel clickable press and hold-confirm
`UpdateClickable` SHALL cancel an active pointer press when `GestureType::kDragStart` is received, and SHALL clear pointer press and hold progress when `kPointerMove` exits `config.bounds`.

#### Scenario: Dragged pointer releases inside button
- **WHEN** a pointer presses inside a button, triggers `GestureType::kDragStart`, and later releases inside `config.bounds`
- **THEN** `UpdateClickable` clears the pointer press on `kDragStart` and reports `clicked == false` on release

#### Scenario: Hold-confirm pointer moves outside button bounds
- **WHEN** a hold-confirm button (`hold_confirm_ms > 0`) is pressed by pointer and `kPointerMove` moves outside `config.bounds`
- **THEN** `UpdateClickable` clears `pressed` and `hold_elapsed_ms` so subsequent ticks outside bounds do not report `confirmed == true`

### Requirement: SpringState converges cleanly under sub-ULP float stagnation
`SpringState::Step` (and `ScrollState` overscroll bounce) SHALL snap to `target` and clear `active` when a non-zero `dt_ms` step produces no change in either `value` or `velocity` due to floating-point quantization.

#### Scenario: Large-magnitude spring target within sub-ULP step distance
- **WHEN** `SpringState` starts at `100000.0f` with target `100000.0625f` and default `SpringConfig`, and `Step(1)` is called repeatedly
- **THEN** `SpringState` converges to `target` with `active == false` in finite steps instead of looping indefinitely
