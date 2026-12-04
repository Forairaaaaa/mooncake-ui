# gates-tooling Specification

## Purpose

Defines automated repository release-gate and verification tooling contracts under `tools/check_gates.py` and `tests/unit/test_check_gates.py`, including L3 link-time section garbage collection, symbol hygiene, and code-size observability checks across build matrices.

## Requirements

### Requirement: Release gate enforces L3 link-time GC and stdio symbol hygiene
`tools/check_gates.py` SHALL run an automated `"L3 link-time GC and symbol hygiene"` gate across both build matrices (`headless` and `headless-all`).

#### Scenario: Gate rejects forbidden stdio formatting symbols in `libmcui_kit.a`
- **WHEN** `tools/check_gates.py` inspects undefined symbols of `build/<matrix>/libmcui_kit.a`
- **THEN** the gate SHALL fail if any `snprintf`, `vsnprintf`, `sprintf`, `vsprintf`, or `printf` symbol (with optional platform leading underscore or ELF version suffix) is referenced.

#### Scenario: Gate verifies minimal L3 probe strips unused widget symbols and reports code size
- **WHEN** `tools/check_gates.py` compiles and links a minimal L3 probe calling only `PageBuilder::Label` and `PageBuilder::Button` against `build/<matrix>/libmcui_{kit,core,render}.a` using `-ffunction-sections -fdata-sections` and platform linker GC (`-Wl,-dead_strip` on Darwin, `-Wl,--gc-sections` on ELF/Linux)
- **THEN** the gate SHALL fail if any forbidden unused widget symbol (`DrawCheckbox`, `DrawRadioItem`, `DrawStepper`, `DrawBadge`, `DrawPageIndicator`, `DrawSwitchItem`, `DrawSegmented`, `DrawSlider`, `DrawImage`, `DrawProgressArc`, `DrawBackdrop`, `DrawRoller`, `DrawNumberFlow`, `DefaultStyles`) or forbidden `stdio` formatter symbol survives in the linked probe, and SHALL include the probe and `default_styles.cc.o` code size metrics in `--json` output.

#### Scenario: Python unit tests cover L3 GC gate logic and CLI integration
- **WHEN** `tests/unit/test_check_gates.py` runs under `unittest`
- **THEN** it SHALL verify symbol matching for Mach-O and ELF formats, platform linker GC flag selection, failure reporting on retained widget or `stdio` symbols, and updated gate ordering/counts in `check_gates.main()`.
