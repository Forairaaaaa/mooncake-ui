# Design: Fix L3 Kit Store Callback UAFs, ScrollView Drag/Inertia Bugs, and Widget Binding Edges

## Files to Modify

- `src/kit/roller.cc`
- `src/kit/number_flow.cc`
- `src/kit/builder.cc`
- `tests/unit/test_kit.cc`

## Technical Approach

### 1. `Roller` Callback UAF & External-Update Precedence (`src/kit/roller.cc`)
- **UAF fix**: `CommitTarget` is called from `UpdateGesture`, `UpdateStep`, and `Advance`. If `props.selected.Set(next)` mutates or clears `context_.kit_state`, any `RollerState&` reference owned by `KitStateStore` becomes dangling.
  - Preferred clean approach: instead of invoking `props.selected.Set(next)` directly inside `CommitTarget`, record a pending commit (`bool has_pending_commit = false; int pending_selected = 0;`) or update `RollerState` first (optimistically / snapshot `result.dragging` and `result.visual_index` after `Advance`), and perform `props.selected.Set(...)` ONLY when safe, OR re-fetch `state = props.state != nullptr ? props.state : context_.kit_state->FindRoller(id)` immediately after `props.selected.Set(...)` and bail cleanly if `state == nullptr` (note: also watch for replacement at same ID — re-fetching by `id` handles reallocation/clear; even safer: capture `int previous_selected = result.selected;`, defer `props.selected.Set(next)` until after `state` updates? Careful: if `Set(next)` returns `false` (read-only binding), `RollerState` must snap/lock back to `result.selected`, so we can check `!props.selected.ReadOnly()` or re-fetch `FindRoller(id)` after `Set(next)` and only touch `state` if `state != nullptr` AND not invalidated). Specifically:
    - If `props.selected.ReadOnly()` or `!props.selected.Valid()`, do not call `Set` and lock back to `result.selected` immediately.
    - When `props.selected.Set(next)` is called, re-resolve `state` (when managed by `context_.kit_state`, call `context_.kit_state->FindRoller(id)`); if `state == nullptr`, stop touching `state` and use `result.selected` for `result.visual_index` / `result.dragging = false`. If `state != nullptr`, finish `LockTarget`/`SnapTo` safely.
- **External-update precedence**: In `PageBuilder::Roller`, when `state->last_selected != result.selected`:
  - Set `const bool external_sync = (state->last_selected != result.selected);`
  - Adopt the external value (existing `dragging = false; velocity = 0; last_selected = result.selected; LockTarget/SnapTo`).
  - Gate `UpdateGesture` and `UpdateStep` behind `if (!external_sync)`.

### 2. `NumberFlow` Custom Hook UAF (`src/kit/number_flow.cc`)
- Before calling `styles_.draw_number_flow`, cache `const bool animating = retained != nullptr && retained->active;`.
- Return `{.rect = rect, .animating = animating};` without dereferencing `retained` after `internal::Draw(...)`.

### 3. `SegmentedControl` Binding Check (`src/kit/builder.cc`)
- Replace unconditional `props.selected.Set(next); state.selected = next; state.changed = true;` with:
  ```cpp
  if (next != state.selected && props.selected.Set(next)) {
    const int committed = clamp_index(props.selected.Get());
    state.changed = committed != state.selected;
    state.selected = committed;
  }
  ```

### 4. `PrepareInteraction` Stale Press Cancellation (`src/kit/builder.cc`)
- When `route.input != nullptr && route.input->type == core::InputEventType::kPointerDown && !AcceptsPointer(id, route.input->pos)`:
  - If `route.slot != nullptr && route.slot->pressed && route.slot->press_source == core::PressSource::kPointer`, set `route.pointer_cancelled = true;` and call `ClearPress(*route.slot);`.
  - Then set `route.input = nullptr;`.

### 5. `ScrollView` Drag Idempotency, Fling Inertia, and Nesting (`src/kit/builder.cc`)
- **Double initial delta (W3-9)**: In `UpdateScroll`, when `GestureRecognizer` emits `kDragStart` (with cumulative `dx, dy` from `start_pos`) followed immediately in the same sample by `kDragMove` (with `movement` from `last_pos`):
  - Notice `GestureRecognizer::ProcessPointer` emits `kDragStart` with `Delta(dx, dy)` and `kDragMove` with `Delta(pos - last_pos)`. On the threshold-crossing frame (especially first move after down where `last_pos == start_pos`), `kDragStart.delta == kDragMove.delta == pos - start_pos`, so applying both doubles the scroll!
  - Fix in `UpdateScroll`: in `kDragStart`, call `state.BeginDrag()` and apply `-delta` ONLY if we track or avoid re-applying on the immediate `kDragMove`—OR even cleaner and completely idempotent across any host buffer size: store `drag_start_offset` or have `kDragStart` call `state.BeginDrag()` and `state.DragBy(-delta, props.scroll_config)` while checking whether `kDragMove` has `gesture.pos == start_pos + start_delta`? Better: check `include/mooncake_ui/core/animator.h` / `ScrollState` — `ScrollState` doesn't have `drag_start_offset` and we must NOT touch L2 `animator.h` here! Look at `UpdateScroll`:
    - If `kDragStart` calls `state.BeginDrag()` and `state.DragBy(-(AxisPosition(gesture.pos, horizontal) - AxisPosition(gesture.start_pos, horizontal)), props.scroll_config)`... wait, if the host dispatches `kDragStart` AND `kDragMove` in two separate `PageBuilder` passes (1 event per frame) OR only dispatches `kDragMove` after `kDragStart`, both have the same `gesture.pos` and `gesture.start_pos`!
    - Specifically, if `kDragStart` ONLY calls `state.BeginDrag()` when `kDragMove` will follow? NO, if host buffer size is 1, `kDragMove` is dropped and only `kDragStart` arrives!
    - So in `ScrollView` (inside `PageBuilder` / `KitStateStore` or `ScrollState`), wait: check existing `test_kit.cc` tests for `ScrollView` to see how `kDragStart` + `kDragMove` are dispatched and asserted! If `kDragStart` calls `state.BeginDrag(); state.DragBy(-delta, props.scroll_config);`, then if `kDragMove` arrives with the exact same `pos` or `elapsed_ms`? Even better: check `test_kit.cc` before editing; if `UpdateScroll` is ambiguous against existing `test_kit.cc` assertions, stop and ask Architect! (Document this explicitly in `tasks.md`.)
- **Fling inertia preservation (W3-10)**: In `UpdateScrollRange` (`src/kit/builder.cc:378-385`):
  - Only adjust `state.offset` and call `state.EndDrag(0.0f)` when `adjustment != 0.0f` AND the scroll view is not actively coasting from a touch fling (or when focus actually changed / `adjustment != 0` during non-touch-fling navigation). At minimum, never call `state.EndDrag(0.0f)` when `adjustment == 0.0f` or when `state.velocity != 0.0f` during a touch fling release (`kDragEnd` in the same frame). Check existing `ScrollView` focus-reveal tests in `test_kit.cc` to preserve all documented focus-reveal behavior while keeping touch fling inertia intact.
- **Nested same-axis `ScrollView` (W3-11)**: In `BeginScrollView` (`src/kit/builder.cc:345-352`):
  - Compute `const bool parent_consumes = scroll.parent != nullptr && scroll.parent->consumes_pointer;` **before** calling `UpdateScroll`.
  - When `parent_consumes` is true, skip `UpdateScroll` (do not start a drag on the child) and propagate `scroll.consumes_pointer = true`.

## Constraints

- Touch only `src/kit/` and `tests/unit/test_kit.cc` (zero edits to `src/core/` or `src/render/`).
- Zero new warnings under `-Wall -Wextra -fno-exceptions -fno-rtti`.
- Minimal invariant-only comments outside `examples/`.
