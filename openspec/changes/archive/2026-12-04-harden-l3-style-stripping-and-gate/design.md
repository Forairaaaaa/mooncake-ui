# Design: Harden `mcui::kit` Default Style Link-Time Stripping and Add GC Gate

## 1. Files to Modify

- `include/mooncake_ui/kit/builder.h` — Change private `PageBuilder::DrawStyled` template signature from taking a `StyleHooks` member pointer to taking `(custom, fallback)` function pointers directly.
- `src/kit/kit_internal.h` — Remove `const StyleHooks& DefaultStyles();` and declare all 20 internal `Draw*` functions in `mcui::kit::internal`.
- `src/kit/default_styles.cc` — Remove `DefaultStyles()` and `kStyles`; move the 20 `Draw*` definitions into `mcui::kit::internal`; remove `#include <cstdio>` and replace `std::snprintf` in `DrawStepper` with a lightweight zero-`stdio` float formatter.
- `src/kit/builder.cc` — Update `PageBuilder::DrawStyled` definition and all 20 widget call sites to pass `(styles_.draw_<widget>, internal::Draw<Widget>)`.
- `CMakeLists.txt` — Add `-ffunction-sections` and `-fdata-sections` to `mcui_compile_settings(target)` so host/Linux/macOS static libraries support section-level GC identically to ESP-IDF and PlatformIO.
- `tests/unit/test_kit.cc` — Add unit tests for `Stepper` default numeric formatting edge cases and display-list replay safety.
- `tools/check_gates.py` — Add `"L3 link-time GC and symbol hygiene"` gate (`check_kit_gc`) checking `libmcui_kit.a` undefined `stdio` symbols, linking a minimal `Label`+`Button` probe with platform GC flags, asserting unused widget and `stdio` symbols are stripped, and recording code-size metrics in `--json` output.
- `tests/unit/test_check_gates.py` — Add unit tests for the new gate and update `main()` gate count/index assertions.

## 2. Internal C++20 Signatures & Dispatch

### `include/mooncake_ui/kit/builder.h` (private helper only — zero public API/ABI change)
```cpp
template <typename Fn, typename... Args>
void DrawStyled(const render::Rect& rect, Fn custom, Fn fallback, Args&&... args);
```

### `src/kit/builder.cc`
```cpp
template <typename Fn, typename... Args>
void PageBuilder::DrawStyled(const Rect& rect, Fn custom, Fn fallback, Args&&... args) {
  if (measuring_ || !IsVisible(rect)) {
    return;
  }
  const Fn draw = custom == nullptr ? fallback : custom;
  void* data = custom == nullptr ? &diagnostics_ : styles_.user_data;
  Draw(context_, rect, draw, std::forward<Args>(args)..., theme_, data);
}
```

Each widget call site passes its own custom hook and direct fallback, e.g.:
- `DrawStyled(device_rect, styles_.draw_card, internal::DrawCard, id, rect);`
- `DrawStyled(rect, styles_.draw_checkbox, internal::DrawCheckbox, id, rect, props, state);`
- `DrawStyled(rect, styles_.draw_stepper, internal::DrawStepper, id, rect, props, state);`
(All 20 call sites updated consistently; `Roller` and `NumberFlow` already dispatch directly in `roller.cc` / `number_flow.cc`.)

### `src/kit/kit_internal.h`
Remove `const StyleHooks& DefaultStyles();` and declare the 20 internal draw functions with signatures matching `StyleHooks`:
- `DrawCard`, `DrawLabel`, `DrawDivider`, `DrawProgressBar`, `DrawProgressArc`, `DrawButton`, `DrawSwitch`, `DrawSlider`, `DrawIcon`, `DrawListItem`, `DrawScrollbar`, `DrawSegmented`, `DrawImage`, `DrawBackdrop`, `DrawCheckbox`, `DrawRadioItem`, `DrawStepper`, `DrawBadge`, `DrawPageIndicator`, `DrawSwitchItem`.

## 3. Zero-`stdio` Stepper Numeric Formatter (`src/kit/default_styles.cc`)

Replace `std::snprintf(formatted, sizeof(formatted), "%.6g", static_cast<double>(state.value))` with a small anonymous-namespace helper:
```cpp
void FormatStepperValue(float value, char (&out)[24]);
```

Invariants:
- Zero heap allocation, zero `<cstdio>` / `printf` / `snprintf` dependency, `-fno-exceptions -fno-rtti` clean.
- `!std::isfinite(value)` writes `"--"`.
- `value == 0.0f` (including `-0.0f`) writes `"0"`.
- Finite non-zero values:
  - Emit leading `'-'` when negative and operate on `double abs_val = std::fabs(static_cast<double>(value))`.
  - Round to 6 significant decimal digits (`sig` in `[100000, 999999]` with base-10 exponent `exp10`), matching `%.6g` precision and compactness:
    - When `-4 <= exp10 < 6`, emit fixed decimal form, trimming trailing fractional zeros and any trailing `'.'` (e.g., `4.0f -> "4"`, `-2.5f -> "-2.5"`, `3.125f -> "3.125"`, `0.00025f -> "0.00025"`).
    - Otherwise emit compact scientific form `d[.ddddd]e±dd` (trimming trailing fractional zeros, e.g., `1e+06` / `1e6` or `1.25e-05` — always NUL-terminated and guaranteed `< 24` bytes).
- Preserve the existing TTF lifetime guard in `DrawStepper`:
  `const bool use_ttf = props.value_text != nullptr || canvas.GetFrameArena() != nullptr;`

## 4. `tools/check_gates.py` — `"L3 link-time GC and symbol hygiene"` Gate

Add `check_kit_gc(root)` in `tools/check_gates.py` and include it in `main()`'s `gates` list (between `"C++ stack frames"` and `"Python unit tests"`, or immediately after `"C++ stack frames"`):

1. **Archive `stdio` hygiene**:
   - Run `nm -u build/<matrix>/libmcui_kit.a` for each matrix in `MATRICES`.
   - Reject undefined symbols matching `^(?:_)?(?:v?sn?printf|printf)(?:@.*)?$` (also checking `__snprintf_chk` / `__sprintf_chk` fortify variants).
2. **Minimal L3 link-time GC probe**:
   - Read the C++ compiler and target flags (e.g., `-arch`, `-target`, `--target=`, `-m32`, `-m64`, `-sysroot`, `-isysroot`) from `build/<matrix>/compile_commands.json` (reusing the `check_matrix_cache` + `compile_commands.json` pattern).
   - Write a minimal `probe.cc` in `tempfile.TemporaryDirectory()` that instantiates `DisplayList`, `Canvas`, and `PageBuilder` and calls ONLY `page.Label({.text = "A"})` and `page.Button({.label = "B"})`.
   - Compile & link `probe.cc` against `build/<matrix>/libmcui_kit.a`, `build/<matrix>/libmcui_core.a`, `build/<matrix>/libmcui_render.a` with `-std=c++20 -O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Iinclude` and platform GC linker flag:
     - `sys.platform == "darwin"`: `-Wl,-dead_strip`
     - otherwise (Linux/ELF): `-Wl,--gc-sections`
   - Run `nm` on the linked probe executable (and `c++filt` if available, or match both mangled substrings like `DrawStepper` / `DefaultStyles` and normalized C symbols) to assert:
     - Zero retained forbidden unused widget symbols: `DrawCheckbox`, `DrawRadioItem`, `DrawStepper`, `DrawBadge`, `DrawPageIndicator`, `DrawSwitchItem`, `DrawSegmented`, `DrawSlider`, `DrawImage`, `DrawProgressArc`, `DrawBackdrop`, `DrawRoller`, `DrawNumberFlow`, `DefaultStyles`.
     - Zero retained/undefined forbidden `stdio` formatter symbols (`snprintf`, `vsnprintf`, `sprintf`, `vsprintf`, `printf`, `__snprintf_chk`, `__sprintf_chk`).
3. **Code-size observability**:
   - Run `size` on the linked probe binary and on `build/<matrix>/CMakeFiles/mcui_kit.dir/src/kit/default_styles.cc.o` (if present) and record parsed text bytes in the gate's JSON payload for regression tracking.

## 5. Memory, Layering & Compliance Invariants

- Zero modifications to `include/mooncake_ui/render/`, `src/render/`, `include/mooncake_ui/core/`, or `src/core/`.
- `libmcui_render.a` and `libmcui_core.a` continue to pass zero undefined heap symbol checks.
- All stack frames stay within existing limits (`1024 B` default, `512 B` for `DirtyTracker::Compute`).
- All non-`examples/` code changes follow `AGENTS.md` §3.1 invariant-only comment rules.
