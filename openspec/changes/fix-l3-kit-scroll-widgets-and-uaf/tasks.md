# Tasks

- [x] 1.1 Fix `Roller` callback UAF in `src/kit/roller.cc` (never dereference freed `KitStateStore` pointer after `props.selected.Set`) and enforce external-update precedence over same-frame gesture/encoder step.
- [x] 1.2 Cache `animating` before invoking `styles_.draw_number_flow` in `src/kit/number_flow.cc` so custom draw hooks mutating `KitStateStore` cannot cause UAF.
- [x] 1.3 Update `PageBuilder::SegmentedControl` in `src/kit/builder.cc` to check `props.selected.Set(next)` return value and read back clamped selection.
- [x] 1.4 Update `PageBuilder::PrepareInteraction` in `src/kit/builder.cc` to cancel stale pointer press slots (setting `route.pointer_cancelled`) when a new `kPointerDown` is rejected by `AcceptsPointer`.
- [x] 1.5 Fix `ScrollView` in `src/kit/builder.cc`: inherit `scroll.parent->consumes_pointer` before child `UpdateScroll`, preserve touch fling inertia in `UpdateScrollRange` when focus reveal should not override a fling, and eliminate `kDragStart` + `kDragMove` double initial delta (verify against existing `test_kit.cc` ScrollView tests; if any existing test contradicts the idempotent drag contract, stop and ask before changing test expectations).
- [x] 2.1 Add unit tests in `tests/unit/test_kit.cc` covering all 8 fixes (including ASan/UBSan-clean `Roller` setter and `NumberFlow` draw-hook store-clear tests).
- [x] 2.2 Run zero-warning `headless` CMake build, `test_kit` and full `tests/unit/` suites, and `python3 tools/check_gates.py`.
