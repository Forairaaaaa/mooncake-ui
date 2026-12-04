# Tasks: Harden `mcui::kit` Default Style Link-Time Stripping and Add GC Gate

## 1. Decouple L3 Default Styles & Enable Section Flags
- [x] Update `include/mooncake_ui/kit/builder.h` private `PageBuilder::DrawStyled` declaration to take `(custom, fallback)` directly.
- [x] Remove `DefaultStyles()` from `src/kit/kit_internal.h` and declare all 20 internal `Draw*` functions in `mcui::kit::internal`.
- [x] Move the 20 `Draw*` functions into `mcui::kit::internal` and remove `DefaultStyles()` / `kStyles` in `src/kit/default_styles.cc`.
- [x] Update `PageBuilder::DrawStyled` and all 20 call sites in `src/kit/builder.cc`.
- [x] Add `-ffunction-sections` and `-fdata-sections` to `mcui_compile_settings` in `CMakeLists.txt`.

## 2. Remove `std::snprintf` from `DrawStepper`
- [x] Remove `#include <cstdio>` and replace `std::snprintf` in `src/kit/default_styles.cc` with `FormatStepperValue(float, char (&)[24])`.
- [x] Add unit tests in `tests/unit/test_kit.cc` covering `Stepper` default numeric formatting edge cases (`0`, `-0.0f`, integers, fractional trimming, large/small magnitudes, `NaN`/`±Inf`, and replay safety with/without `FrameArena`).

## 3. Add L3 Link-Time GC & Symbol Hygiene Gate
- [x] Implement `check_kit_gc` in `tools/check_gates.py` and register `"L3 link-time GC and symbol hygiene"` in `main()`.
- [x] Add unit tests for the new gate and update `main()` gate assertions in `tests/unit/test_check_gates.py`.

## 4. Verification
- [x] Verify zero-warning `headless` and `headless-all` builds and all CTest suites pass.
- [x] Run `python3 tools/check_gates.py --json` and verify all gates pass, capturing `default_styles.cc.o` and minimal L3 probe text sizes.
- [x] Verify zero L1/L2 file modifications, comment compliance per `AGENTS.md` §3.1, and clean `git diff --check`.
- [x] Do NOT run `openspec archive` until Architect / Reviewer sign-off.
