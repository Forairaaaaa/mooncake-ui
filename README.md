English | [中文](README.zh-CN.md)

# MooncakeUI

**Game-engine creative freedom for embedded UI, with full control over every pixel, byte, and frame.**

MooncakeUI is an Agent-native C++20 graphics engine and UI toolkit for embedded devices. Built around a lightweight 2D compositor with opt-in interaction and widget layers, it leaves how the interface looks, moves, and feels up to your application—while keeping memory layout, rendering paths, and display updates directly tunable for your hardware.

<img width="960" height="240" alt="mooncake-ui-light" src="https://github.com/user-attachments/assets/9a3c4506-9989-4fd1-a725-6918f95ad1ab" />

<img width="960" height="240" alt="mooncake-ui-dark" src="https://github.com/user-attachments/assets/2f34e9ba-2e72-47ca-a42b-39929f801437" />


<p align="center">
  <a href="https://forairaaaaa.github.io/mooncake-ui/">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="https://github.com/user-attachments/assets/06233200-fcc5-43ab-ba76-bd858a10ed1b">
      <source media="(prefers-color-scheme: light)" srcset="https://github.com/user-attachments/assets/35439ef8-c17f-427e-826c-ea5a00480e3d">
      <img alt="MooncakeUI interactive demos" src="https://github.com/user-attachments/assets/35439ef8-c17f-427e-826c-ea5a00480e3d" width="960">
    </picture>
  </a>
</p>

<p align="center">
  <a href="https://forairaaaaa.github.io/mooncake-ui/"><strong>Live WASM Workbench</strong></a>
  ·
  <a href="examples/apps">Example Sources</a>
</p>

## Agent-native Development Experience

AI agents can consult the [architecture guide](docs/ARCHITECTURE.md), [API reference](docs/api/index.md), and bundled [`mooncake-ui` skill](skills/mooncake-ui/SKILL.md) to evaluate MooncakeUI and implement interfaces directly, then check visual output, dirty regions, and rendering workload using screenshots, overlays, and per-frame stats from the headless simulator.

### Quick Overview

For an AI agent that can read web pages.

```text
What kinds of embedded projects is MooncakeUI a good fit for?
Use an example to explain which problems it solves and which decisions it leaves to the application.

https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
```

### Evaluate MooncakeUI for Your Project

For a coding agent with access to your project.

```text
Look at this project's code and hardware constraints. Is adopting MooncakeUI worth it compared with keeping the current approach? Why?
If the decision depends on how it performs on the device, what's the simplest way to test that?

Keep the review read-only.

https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md
```

### Install the Agent Skill

The [`mooncake-ui`](skills/mooncake-ui/SKILL.md) skill covers API usage, hardware and memory budgets, simulation, and profiling. It can be used alongside design skills such as [impeccable](https://github.com/pbakaus/impeccable).

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

## Highlights

* **Fast 2D compositing engine (`mcui::render`)**: Supports O(N) automatic dirty-rect diffing, O(1) Ping-Pong display-list swapping, and full-frame, narrow-rect DMA staging, and async dual-strip scheduling. Includes SDF anti-aliasing, multiline text layout, nine-slice scaling, and `Alpha8` masking with zero implicit heap allocation on hot paths.
* **Opt-in rendering extensions**: Provides vector paths, 2.5D perspective mesh blitting (`BlitMesh` / `BlitQuad`), declarative rounded `BackdropBlur`, blur and shadow filters, runtime TTF rendering (with lazy validation and per-glyph overflow skip), and QOI / PNG / JPEG / GIF decoding. All extensions default to `OFF` and compile in only when enabled to keep resource usage controlled.
* **Style-agnostic interaction core (`mcui::core`)**: Unifies touch, physical key, and rotary encoder focus navigation, with a modal layer stack, zero-copy snapshot transitions, zero-heap reactive bindings, and spring and inertial physics. Imposes no visual styles and no layout tree, leaving visual design unconstrained.
* **Lightweight widget kit (`mcui::kit`)**: Provides a single-pass `PageBuilder` and common widgets to simplify settings pages, lists, and dialogs on fixed-size small screens. Avoids a heavy multi-pass layout engine while exposing lower L1/L2 layers through `CustomCanvas` and `CustomInteractive`.
* **Pluggable display backends and open hooks**: Supports LovyanGFX, M5GFX, OpenGL ES 3.0 / OpenGL 3.3 Core / WebGL 2.0 GPU rendering (`GlesRenderer` directly replaying `DisplayList` with zero per-frame readback), Linux DRM/KMS, SDL, and custom display backends, exposing `IRasterizer::FinishSurface` and `IBlitFillAccelerator` for 2D hardware synchronization and acceleration, plus `StyleHooks` for custom draw overrides.
* **Cross-platform simulation and observability**: The headless CLI exports PNGs, dirty-rect overlays and JSON statistics. The [WASM workbench](https://forairaaaaa.github.io/mooncake-ui/) supports live resizing, corner-radius adjustment and switching between WebGL 2.0 and CPU rendering. Explicit diagnostic counters (`TruncatedTextCount`, `IgnoredTransformCount`, `LastTtfDroppedGlyphs`, `FrameStats`) support a tight build-verify-iterate loop.
* **Multi-ecosystem integration and permissive licensing**: Works with CMake, ESP-IDF, and PlatformIO under MIT and compatible permissive open-source licenses across the library and bundled dependencies.

## Documentation

* [Example apps and platform support](examples/README.md)
* [API Reference Index](docs/api/index.md) — Public C++20 API reference for L1, L2, L3, and backends
* [Architecture Overview](docs/ARCHITECTURE.md) — Layer responsibilities, boundaries, and repository structure
* [L1 Render Engine Reference](docs/L1_ARCHITECTURE.md) — Rendering pipeline, memory model, and hardware acceleration hook
* [L3 Default Theme Guide](docs/L3_DEFAULT_THEME.md) — Design tokens and widget geometry for the `mcui::kit` default skin
* [Development & Simulation Guide](docs/DEVELOPMENT.md) — Headless CLI, WASM workbench, Docker builds, and device flashing

## License

[MIT License](LICENSE)
