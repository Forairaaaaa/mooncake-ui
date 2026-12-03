# Proposal: Harden L2 Core Binding Lifetime, Gesture/Clickable Filtering, and Spring Convergence

## Why

The L2 (`mcui::core`) horizontal audit uncovered four P1 defects affecting memory safety, touch interaction accuracy, and idle-sleep convergence:

1. `UpdateToggleable` and `UpdateRange` call `WriteAndRead`, which invokes `binding.Get()` immediately after `binding.Set(next)`. When a `Binding::FromObservable` observer destroys the `Observable` inside `NotifyAll()`, `NotifyAll()` returns safely, but the subsequent `binding.Get()` reads freed memory (UAF).
2. `GestureRecognizer::ProcessPointer` only checks `drag_threshold_px` on `kPointerMove`. A `kPointerUp` far from `start_pos` with no intervening move emits `kTap`, and `UpdateClickable` only checks `gesture->pos` (not `gesture->start_pos`), causing false taps on unrelated controls.
3. `UpdateClickable` does not cancel an active pointer press on `kDragStart` and does not clear/cancel hold-confirm progress when `kPointerMove` exits `config.bounds`, allowing dragged gestures to trigger clicks/toggles or complete holds outside the widget.
4. `SpringState::Step` (and `ScrollState` bounce reusing `AdvanceSpring`) can remain permanently `active == true` at large float magnitudes when single-step deltas fall below half an ULP, preventing the host from entering idle sleep.

## What Changes

- Add zero-heap publisher-lifetime awareness to `ObservableBase::NotifyAll()` and `Binding<T>` (`SetAndRead` / `Observable<T>::SetAndRead`) so `WriteAndRead` in `src/core/behaviors.cc` never dereferences a destroyed `Observable<T>` while preserving read-back of clamped values for live bindings.
- Enforce `distance < config_.drag_threshold_px` before emitting `kTap` on `kPointerUp` in `src/core/gesture.cc`, and require `ContainsPoint(config.bounds, gesture->start_pos)` for `kTap` in `UpdateClickable`.
- Cancel pointer press on `kDragStart` and cancel/clear pointer press & hold progress when `kPointerMove` leaves `config.bounds` in `UpdateClickable` (`src/core/behaviors.cc`).
- Detect quantized float stagnation (`next_value == spring.value && next_velocity == spring.velocity` after a non-zero `dt_ms` step) in `AdvanceSpring` (`src/core/animator.cc`) and snap to `spring.target`.

## Capabilities

### New Capabilities

- `l2-core`: Headless L2 interaction invariants covering zero-heap `Observable`/`Binding` write-and-read lifetime safety, tap/drag/hold filtering in `GestureRecognizer` and `UpdateClickable`, and sub-ULP spring convergence.

## Impact & Non-Goals

- **Public API impact**: Backward-compatible addition of a lightweight `Binding<T>::SetAndRead(const T& next, T& out) const` (or equivalent) if needed, preserving all existing `Observable<T>` and `Binding<T>` signatures and zero-heap guarantees (`libmcui_core.a` remains at 0 heap symbols).
- **Non-Goals**: Does not modify `mcui::render` or `mcui::kit` (`ScrollView`, `Roller`, `NumberFlow`, `SegmentedControl` fixes live in `fix-l3-kit-scroll-widgets-and-uaf`).
