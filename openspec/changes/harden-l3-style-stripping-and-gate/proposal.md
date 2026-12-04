# Proposal: Harden `mcui::kit` Default Style Link-Time Stripping and Add GC Gate

## Why

After `expand-l3-kit-widgets` added 6 new default widget draw routines to `src/kit/default_styles.cc`, Flash code in `default_styles.cc` grew by 5,729 B, and existing tests and release gates failed to detect the regression. Two structural issues caused this:

1. **Monolithic `DefaultStyles()` function-pointer table defeats link-time GC**: `src/kit/default_styles.cc` registers all 20 default `Draw*` functions inside a single `static constexpr StyleHooks kStyles` aggregate returned by `internal::DefaultStyles()`, and `PageBuilder::DrawStyled` dispatches through `internal::DefaultStyles().*hook`. Referencing any single L3 widget (e.g., `Label` or `Button`) forces the linker to retain `kStyles` and all 20 `Draw*` implementations—even when `-ffunction-sections -fdata-sections -Wl,--gc-sections` (or `-Wl,-dead_strip`) is enabled.
2. **Implicit `std::snprintf` dependency in `DrawStepper`**: `DrawStepper` formats default numeric values with `std::snprintf(formatted, sizeof(formatted), "%.6g", ...)`. Because `DefaultStyles()` pinned `DrawStepper` into every L3 binary, any L3 firmware also pulled in floating-point `snprintf` (`stdio` formatter) symbols.
3. **Missing release gate**: `tools/check_gates.py` verifies build/tests, L1/L2 heap symbols, stack frames, Python tests, and headless pixel parity, but has no automated link-time GC probe or forbidden `stdio` symbol check for `mcui::kit`.

## What Changes

- **Decouple default style dispatch (Option A — direct per-widget fallback)**:
  - Remove `internal::DefaultStyles()` and its monolithic `StyleHooks` table from `src/kit/default_styles.cc` and `src/kit/kit_internal.h`.
  - Expose each default `Draw*` function directly in `mcui::kit::internal` and update private `PageBuilder::DrawStyled` to accept `(custom_hook, fallback_fn)` directly so each `PageBuilder::<Widget>` references only its own default draw function.
  - Enable `-ffunction-sections` and `-fdata-sections` in `mcui_compile_settings` in `CMakeLists.txt` so host/Linux ELF static libraries match embedded toolchains (ESP-IDF / PlatformIO) for section-level GC.
- **Remove `std::snprintf` from `DrawStepper`**:
  - Replace `std::snprintf("%.6g", ...)` in `src/kit/default_styles.cc` with a minimal, zero-heap, zero-`stdio` internal float formatter and remove `<cstdio>`.
  - Add unit tests in `tests/unit/test_kit.cc` covering `Stepper` default numeric formatting edge cases and display-list replay safety.
- **Add L3 link-time GC and symbol hygiene gate**:
  - Extend `tools/check_gates.py` with a new gate that checks `libmcui_kit.a` for forbidden `stdio` formatter symbols and links a minimal L3 probe (`Label` + `Button` only) with section GC to verify unused widget draw functions and `stdio` formatters are stripped, while reporting code sizes in `--json` output.
  - Add unit test coverage in `tests/unit/test_check_gates.py`.

## Non-Goals

- No public C++20 API or ABI changes to `Theme`, `StyleHooks`, `PageContext`, widget `Props`/`Result` structs, or `PageBuilder` public methods.
- No changes to L1 (`mcui::render`) or L2 (`mcui::core`).
- No splitting of `builder.cc` or `default_styles.cc` into per-widget `.cc` files (Option A relies on direct per-widget symbol references + `-ffunction-sections -fdata-sections` + linker section GC).

## Impact

- **Public API / ABI**: Zero breaking or additive public API changes (only private `PageBuilder::DrawStyled` and internal `mcui::kit::internal` declarations change).
- **Flash / Memory**: Eliminates forced retention of unused L3 default styles and eliminates implicit `snprintf` linkage from `mcui::kit`.
- **Capabilities**: Extends `openspec/specs/l3-kit/spec.md` and adds `openspec/specs/gates-tooling/spec.md` upon archive.
