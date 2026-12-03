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
