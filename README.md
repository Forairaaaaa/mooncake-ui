English | [中文](README.zh-CN.md)

# MooncakeUI

An Agent-native C++20 graphics engine and UI development toolkit for embedded devices.

## Agent-native Development Experience

From architecture comprehension and technical evaluation to UI implementation and simulation, MooncakeUI ships agent-oriented documentation and engineering skills so AI agents understand the library accurately and participate in the full embedded UI workflow.

### Quick Overview

Paste the prompt below into any AI agent that can read URLs to evaluate the library's design trade-offs, practical value, and boundaries.

```text
Read the following MooncakeUI documents:

- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md

From an embedded developer's perspective, briefly explain:

- **Core positioning**: What it is and what problem it solves.
- **Layered architecture**: Each layer's responsibilities and best-fit scenarios.
- **Design value**: How it balances rendering efficiency, visual freedom, and resource control.
- **Agent-native**: How it supports a closed loop across design, implementation, and simulator verification.
- **Boundaries**: When it is worth adopting and when it is not a good fit.

End with one short paragraph giving an overall assessment that distills MooncakeUI's core differentiating value instead of repeating the points above.

Use 1-2 sentences per bullet, and keep the entire response under 250 words.

Focus on design trade-offs and practical engineering value; do not list APIs or implementation details. Read only the files above without crawling the repo or source code, and do not speculate on undocumented capabilities.
```

### Evaluate on Your Existing Project

Paste the prompt below into a coding agent with access to your repository to assess MooncakeUI's integration value and adoption path under real engineering constraints.

```text
Read the following MooncakeUI documents:

- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md

Based on this project's hardware platform, display driver, resource constraints, and current UI implementation, provide a concise integration assessment:

- **Project fit**: How well MooncakeUI matches this project's requirements.
- **Integration opportunities**: Recommend at most 2 specific modules, covering current issues, recommended layers, and expected gains.
- **Adoption path**: Outline the minimal viable integration path.
- **Engineering risks**: Highlight the most critical resource constraints and migration risks.

End with one short paragraph giving an overall recommendation: whether it is worth adopting, the primary decision basis, and the most valuable next step. If the gains are unclear, state directly that adoption is not recommended or requires further validation.

Keep the entire response under 300 words. Do not recap the library overview, do not output full migration code, and do not modify any project files.

Consult specific API or reference docs only when necessary — do not perform a full scan. Do not force a recommendation, and do not invent APIs or performance numbers.
```

### Install the Agent Skill for Production Workflows

Install the bundled [`mooncake-ui`](skills/mooncake-ui/SKILL.md) skill to equip coding agents with MooncakeUI's end-to-end engineering workflow — hardware and memory budgeting, layer selection, visual and motion implementation, exact API usage, simulator verification, and performance tuning.

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

This lets agents move beyond code generation to design, implement, verify, and iterate under explicit engineering constraints.

## Highlights

Built on fast 2D compositing with flexible visual and motion customization, pairing an Agent-native workflow with a closed-loop simulator for bespoke embedded UI design and development.

* **Fast 2D compositing engine (`mcui::render`)**: Supports O(N) automatic dirty-rect diffing, O(1) Ping-Pong display-list swapping, and full-frame, narrow-rect DMA staging, and async dual-strip scheduling. Includes SDF anti-aliasing, multiline text layout, nine-slice scaling, and `Alpha8` masking with zero implicit heap allocation on hot paths.
* **Opt-in rendering extensions**: Provides vector paths, blur and shadow filters, runtime TTF rendering (with lazy validation and per-glyph overflow skip), and QOI / PNG / JPEG / GIF decoding. All extensions default to `OFF` and compile in only when enabled to keep resource usage controlled.
* **Style-agnostic interaction core (`mcui::core`)**: Unifies touch, physical key, and rotary encoder focus navigation, with a modal layer stack, zero-copy snapshot transitions, zero-heap reactive bindings, and spring and inertial physics. Imposes no visual styles and no layout tree, leaving visual design unconstrained.
* **Lightweight widget kit (`mcui::kit`)**: Provides a single-pass `PageBuilder` and common widgets to simplify settings pages, lists, and dialogs on fixed-size small screens. Avoids a heavy multi-pass layout engine while exposing lower L1/L2 layers through `CustomCanvas` and `CustomInteractive`.
* **Pluggable display backends and open hooks**: Supports LovyanGFX, M5GFX, SDL, and custom display backends, exposing `IRasterizer::FinishSurface` and `IBlitFillAccelerator` for 2D hardware synchronization and acceleration, plus `StyleHooks` for custom draw overrides.
* **Cross-platform simulation and observability**: Ships a zero-dependency `HeadlessBackend` and a browser-based `WasmBackend` workbench exporting rendered PNGs, dirty-rect overlays, and JSON stats. Explicit diagnostic counters (`TruncatedTextCount`, `IgnoredTransformCount`, `LastTtfDroppedGlyphs`, `FrameStats`) support a tight build-verify-iterate loop.
* **Multi-ecosystem integration and permissive licensing**: Works with CMake, ESP-IDF, and PlatformIO under MIT and compatible permissive open-source licenses across the library and bundled dependencies.

## Documentation

* [API Reference Index](docs/api/index.md) — Public C++20 API reference for L1, L2, L3, and backends
* [Architecture Overview](docs/ARCHITECTURE.md) — Layer responsibilities, boundaries, and repository structure
* [L1 Render Engine Reference](docs/L1_ARCHITECTURE.md) — Rendering pipeline, memory model, and hardware acceleration hook
* [L3 Default Theme Guide](docs/L3_DEFAULT_THEME.md) — Design tokens and widget geometry for the `mcui::kit` default skin
* [Development & Simulation Guide](docs/DEVELOPMENT.md) — Headless CLI, WASM workbench, Docker builds, and device flashing

## License

[MIT License](LICENSE)
