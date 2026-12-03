# Tasks

- [ ] 1.1 Update `ObservableBase::NotifyAll()` in `include/mooncake_ui/core/observable.h` and `src/core/observable.cc` to return survival `bool`, add `Observable<T>::SetAndRead` and `Binding<T>::SetAndRead`, and route `WriteAndRead` in `src/core/behaviors.cc` through `Binding<T>::SetAndRead`.
- [ ] 1.2 Enforce `distance < config_.drag_threshold_px` before emitting `kTap` on `kPointerUp` in `src/core/gesture.cc`, and require `start_pos` inside `config.bounds` for `kTap` in `UpdateClickable` (`src/core/behaviors.cc`).
- [ ] 1.3 Cancel pointer press on `kDragStart` and clear pointer hold press when `kPointerMove` exits `config.bounds` in `UpdateClickable` (`src/core/behaviors.cc`).
- [ ] 1.4 Snap to target on sub-ULP position+velocity stagnation in `AdvanceSpring` (`src/core/animator.cc`).
- [ ] 2.1 Add unit tests covering: `Observable` self-destruction inside `UpdateToggleable` and `UpdateRange` (under ASan/UBSan-clean execution), distant `PointerUp` without `PointerMove`, synthetic `kTap` with out-of-bounds `start_pos`, `kDragStart` cancelling click, `kPointerMove` exiting bounds cancelling hold-confirm, and large-magnitude `SpringState` (`100000.0f -> 100000.0625f`) converging to `active == false`.
- [ ] 2.2 Run zero-warning `headless` CMake build, all `tests/unit/` suites (especially L2 core + L3 kit regression), and `python3 tools/check_gates.py`.
