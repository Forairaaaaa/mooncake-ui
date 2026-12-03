# Design: Harden L2 Core Binding Lifetime, Gesture/Clickable Filtering, and Spring Convergence

## Files to Modify

- `include/mooncake_ui/core/observable.h`
- `src/core/observable.cc`
- `src/core/behaviors.cc`
- `src/core/gesture.cc`
- `src/core/animator.cc`
- `tests/unit/test_observable.cc`
- `tests/unit/test_input_gesture.cc`
- `tests/unit/test_focus_hit.cc` (or existing behavior/animator unit test file where `UpdateClickable` / `SpringState` are tested)

## Technical Approach

### 1. Zero-Heap Safe `WriteAndRead` (`observable.h`, `observable.cc`, `behaviors.cc`)
- `ObservableBase::NotifyAll()` already maintains a stack-allocated `NotificationCursor` whose `owner` is cleared to `nullptr` by `~ObservableBase()`.
- Change `ObservableBase::NotifyAll()` (protected) to return `bool` (`return cursor.owner != nullptr;`), reporting whether `this` survived notification.
- Add a helper on `Observable<T>`:
  ```cpp
  bool SetAndRead(const T& value, T& out) {
    if (value == value_) {
      out = value_;
      return false;
    }
    value_ = value;
    const bool alive = NotifyAll();
    out = alive ? value_ : value;
    return true;
  }
  ```
- Extend `Binding<T>` with an optional internal `SetReadFn = bool (*)(void* ctx, const T& next, T& out)` (default `nullptr`) and public `bool SetAndRead(const T& next, T& out) const`:
  - `FromObservable(obs)` populates `SetReadFn` to call `obs.SetAndRead(next, out)` (returning `true` when `Valid() && !ReadOnly()`, writing `out` safely without dereferencing a destroyed `obs`).
  - `FromPointer` / `FromCallbacks` keep `SetReadFn == nullptr`; `Binding<T>::SetAndRead` falls back to `if (!Set(next)) return false; out = Get(); return true;`.
- Update `WriteAndRead` in `src/core/behaviors.cc` to call `binding.SetAndRead(next, value)` and return `value != previous`.
- Keeps `libmcui_core.a` strictly zero-heap and preserves all existing `Binding<T>` public constructors/factories/methods.

### 2. Tap Distance & Start-Bounds Check (`gesture.cc`, `behaviors.cc`)
- In `GestureRecognizer::ProcessPointer` (`src/core/gesture.cc`), in the `kPointerUp` branch when `!dragging_ && !long_press_fired_`:
  - Only emit `GestureType::kTap` if `distance < config_.drag_threshold_px` (or `config_.drag_threshold_px <= 0`).
- In `UpdateClickable` (`src/core/behaviors.cc`), require `ContainsPoint(config.bounds, gesture->start_pos) && ContainsPoint(config.bounds, gesture->pos)` for `GestureType::kTap`.

### 3. Drag-Start & Pointer-Exit Cancellation (`behaviors.cc`)
- In `UpdateClickable`:
  - When `gesture != nullptr && gesture->type == GestureType::kDragStart` and `slot != nullptr && slot->press_source == PressSource::kPointer`, call `SetPressSource(slot, PressSource::kNone)`.
  - In `switch (input->type)`, handle `InputEventType::kPointerMove`: if `hold` is active and `slot != nullptr && slot->press_source == PressSource::kPointer && !ContainsPoint(config.bounds, input->pos)`, call `SetPressSource(slot, PressSource::kNone)`.

### 4. Sub-ULP Spring Stagnation Convergence (`animator.cc`)
- In `AdvanceSpring` (`src/core/animator.cc`), capture `const float prev_value = spring.value; const float prev_velocity = spring.velocity;` before writing results.
- Compute `const float next_value = FiniteFloat(state.error + spring.target);` and `const float next_velocity = FiniteFloat(state.scaled_velocity * frequency);`.
- If `finished() || !std::isfinite(state.error) || !std::isfinite(state.scaled_velocity) || (next_value == prev_value && next_velocity == prev_velocity)` (since `seconds > 0.0` at that point), call `spring.SnapTo(spring.target)`.

## Constraints

- Zero implicit heap allocations in `mcui::core`.
- Zero new warnings under `-Wall -Wextra -fno-exceptions -fno-rtti`.
- Minimal invariant-only comments outside `examples/`.
