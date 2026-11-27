English | [中文](README.zh-CN.md)

# MooncakeUI

An AI-native, agent-ready C++20 graphics and UI toolkit for embedded systems.

## Explore with an AI agent

### TL;DR

```text
Read:
https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md

In under 200 words, explain what MooncakeUI is, how its layered architecture
is organized, and when to use each layer. Use only what the document says,
and say so when something is not covered.
```

*Paste into any AI agent that can read URLs.*

### Evaluate on your project

```text
Read:
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md

Inspect this project's display driver, memory budget, and UI screens.
Identify the top 3 places where MooncakeUI would simplify the code or reduce
overhead, recommend the right layer combination for each, and sketch the
simplest screen in your reply using only documented APIs.
Do not modify any project files.
```

*Paste into a coding agent open in your repo.*

### Install the bundled skill

Install [`mooncake-ui`](skills/mooncake-ui/SKILL.md) to equip coding agents with MooncakeUI's end-to-end embedded UI workflow — hardware and memory budgeting, layering, visual/motion craft, exact APIs, simulation, and performance tuning:

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

## Highlights

* **Three independent layers**: Use the rendering layer, interaction core, or declarative widget kit independently without locking into a host app architecture; zero implicit heap allocation on hot paths avoids both raw GFX boilerplate and heavy framework overhead.
* **2D compositing renderer**: Built-in automatic dirty-rect diffing, full-frame and async dual-strip DMA scheduling, SDF anti-aliasing, multiline text layout, nine-slice scaling, and general alpha masking.
* **Opt-in extensions**: Vector paths, blur and shadow filters, runtime TTF, and image/GIF codecs are off by default and only compiled in when enabled.
* **Multi-input interaction and motion physics**: Unified touch, physical key, and rotary encoder focus navigation with a modal layer stack, page transitions, reactive bindings, and spring/inertial motion.
* **Zero-fork extensibility**: Pairs with LovyanGFX, SDL, or any custom display backend, exposing hardware 2D acceleration hooks, style overrides, and lower-layer escape hatches.
* **Host simulation and diagnostics**: Zero-dependency headless simulator exporting rendered PNGs, dirty-rect overlays, and JSON diagnostics alongside a browser WASM workbench for off-device verification and tuning.
* **Agent-ready skills**: Ships with the cross-agent [`mooncake-ui`](skills/mooncake-ui/SKILL.md) skill covering hardware/accelerator integration, layer selection, performance tuning, rendering techniques, simulation, and visual review workflows with third-party skills like `$impeccable`.
* **Multi-ecosystem and permissive licensing**: Supports CMake, ESP-IDF, and PlatformIO under permissive open-source licenses across the library and bundled dependencies.

## Documentation

* [API Reference Index](docs/api/index.md) — Public C++20 API reference for L1 / L2 / L3 and backends
* [Architecture Overview](docs/ARCHITECTURE.md) — Three-layer boundaries and repository structure
* [L1 Render Engine Reference](docs/L1_ARCHITECTURE.md) — Rendering pipeline, memory model, and hardware acceleration hook
* [L3 Default Theme Guide](docs/L3_DEFAULT_THEME.md) — Design tokens and widget geometry for the `mcui::kit` default skin
* [Development & Simulation Guide](docs/DEVELOPMENT.md) — Headless CLI, WASM workbench, Docker builds, and device flashing

## License

[MIT License](LICENSE)
