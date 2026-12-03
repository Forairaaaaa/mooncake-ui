# Proposal: Fix L3 Kit Store Callback UAFs, ScrollView Drag/Inertia Bugs, and Widget Binding Edges

## Why

The L3 (`mcui::kit`) horizontal audit identified eight P1 defects across `Roller`, `NumberFlow`, `SegmentedControl`, `Slider`, and `ScrollView`:

1. `Roller` (`src/kit/roller.cc:77`) continues writing to `state` (`state.last_selected`, `LockTarget`, `Advance`, `state->dragging`) after invoking `props.selected.Set(next)`. If the synchronous setter clears or mutates `KitStateStore`, those writes access freed memory (UAF).
2. `NumberFlow` (`src/kit/number_flow.cc:544-550`) reads `retained->active` after invoking a custom `styles_.draw_number_flow` hook, causing UAF if the hook clears or replaces the store entry.
3. `SegmentedControl` (`src/kit/builder.cc:787`) ignores the return value and post-write readback of `props.selected.Set(next)`, reporting `changed == true` and drawing the requested index even for read-only or clamping bindings.
4. `PrepareInteraction` (`src/kit/builder.cc:615`) nulls out a `kPointerDown` targeting another widget without cancelling an active pointer press on the current widget, causing `Slider` A to miss its `cancelled` edge and potentially report a spurious `committed` edge when widget B releases.
5. `ScrollView` (`src/kit/builder.cc:40-44`) applies `-delta` on both `GestureType::kDragStart` and `GestureType::kDragMove` when a threshold-crossing move emits both events, doubling the initial scroll displacement (and making scroll distance depend on the host event buffer capacity).
6. `EndScrollView` / `UpdateScrollRange` (`src/kit/builder.cc:378-385`) unconditionally calls `state.EndDrag(0.0f)` whenever a focused child exists—even when focus adjustment is zero—wiping out touch fling inertia immediately after `UpdateScroll` sets release velocity.
7. Nested same-axis `ScrollView`s (`src/kit/builder.cc:345-352`) run child `UpdateScroll` before inheriting `scroll.parent->consumes_pointer`, allowing both parent and child to enter dragging simultaneously.
8. `Roller` (`src/kit/roller.cc:351-372`) syncs an external model change into `state->last_selected` but still processes queued gesture/encoder input in the same frame, overwriting the external update.

## What Changes

- Eliminate callback UAFs in `Roller` (`src/kit/roller.cc`) and `NumberFlow` (`src/kit/number_flow.cc`).
- Check `props.selected.Set(next)` and read back the clamped value in `PageBuilder::SegmentedControl` (`src/kit/builder.cc`).
- Cancel stale pointer press slots (and mark `route.pointer_cancelled`) in `PageBuilder::PrepareInteraction` when a new `kPointerDown` is rejected by `AcceptsPointer`.
- Fix `ScrollView` in `src/kit/builder.cc`: make `kDragStart` + `kDragMove` idempotent (no double initial delta), preserve touch fling velocity when focus reveal is not needed, and inherit `scroll.parent->consumes_pointer` before running child `UpdateScroll`.
- Enforce external-update precedence in `PageBuilder::Roller` by skipping writable gesture/step mutations in the frame an external model change is adopted.

## Capabilities

### New Capabilities

- `l3-kit`: L3 widget kit safety and interaction invariants covering `KitStateStore` callback lifetime safety, `SegmentedControl` and `Slider` binding/edge accuracy, `ScrollView` drag/inertia/nesting semantics, and `Roller` external-update precedence.

## Impact & Non-Goals

- **Public API impact**: None. All fixes stay inside `src/kit/` and `tests/unit/test_kit.cc`.
- **Non-Goals**: Does not change L1 (`mcui::render`) or L2 (`mcui::core`), and does not alter default theme visual tokens or control hit heights (deferred to a separate visual polish change).
