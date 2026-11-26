<h1 align="center">
  Mooncake UI
</h1>

<!--LOGO--->

<div align="center" style="margin: 20px 0; display: flex; justify-content: center; flex-wrap: wrap; gap: 12px;">
  <!--Native PC Platforms--->
  <img src="https://img.shields.io/badge/Windows-0078D6.svg?style=for-the-badge&logo=windows&logoColor=white" alt="Windows">
  <img src="https://img.shields.io/badge/Linux-FCC624.svg?style=for-the-badge&logo=linux&logoColor=black" alt="Linux">
  <img src="https://img.shields.io/badge/macOS-000000.svg?style=for-the-badge&logo=apple&logoColor=white" alt="macOS">
  <img src="https://img.shields.io/badge/Web%20(Chrome)-4285F4.svg?style=for-the-badge&logo=googlechrome&logoColor=white" alt="Web (Chrome)">
  <!--ESPRESSIF Badge-->
  <img src="https://img.shields.io/badge/espressif-E7352C.svg?style=for-the-badge&logo=espressif&logoColor=white">
  <!---Zephyr RTOS Badge-->
  <img src="https://img.shields.io/badge/Zephyr%20RTOS-005A9C.svg?style=for-the-badge&logo=zephyr&logoColor=white" alt="Zephyr RTOS">
  <!---Platform IO Badge-->
  <img src="https://img.shields.io/badge/PlatformIO-F5822A.svg?style=for-the-badge&logo=PlatformIO&logoColor=white">  
  
</div>

<p align="center">
  English | <a href="README_zh_CN.md">简体中文</a>
</p>

An AI-native, agent-ready C++20 graphics and UI toolkit for embedded systems.

## Highlights

* **Three independent layers**: Use the rendering layer, interaction core, or declarative widget kit independently without locking into a host app architecture; zero implicit heap allocation on hot paths avoids both raw GFX boilerplate and heavy framework overhead.
* **2D compositing renderer**: Built-in automatic dirty-rect diffing, full-frame and async dual-strip DMA scheduling, SDF anti-aliasing, multiline text layout, nine-slice scaling, and general alpha masking.
* **Opt-in extensions**: Vector paths, blur and shadow filters, runtime TTF, and image/GIF codecs are off by default and only compiled in when enabled.
* **Multi-input interaction and motion physics**: Unified touch, physical key, and rotary encoder focus navigation with a modal layer stack, page transitions, reactive bindings, and spring/inertial motion.
* **Zero-fork extensibility**: Pairs with LovyanGFX, SDL, or any custom display backend, exposing hardware 2D acceleration hooks, style overrides, and lower-layer escape hatches.
* **Host simulation and diagnostics**: Zero-dependency headless simulator exporting rendered PNGs, dirty-rect overlays, and JSON diagnostics alongside a browser WASM workbench for off-device verification and tuning.
* **Agent-ready skills**: Ships with the cross-agent [`mooncake-ui`](skills/mooncake-ui/SKILL.md) skill covering hardware/accelerator integration, layer selection, performance tuning, rendering techniques, simulation, and visual review workflows with third-party skills like `$impeccable`.
* **Multi-ecosystem and permissive licensing**: Supports CMake, ESP-IDF, and PlatformIO under permissive open-source licenses across the library and bundled dependencies.

## Quick Start with AI Agents

Install the bundled [`mooncake-ui`](skills/mooncake-ui/SKILL.md) skill:

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

## Documentation

* [API Reference Index](docs/api/index.md) — Public C++20 API reference for L1 / L2 / L3 and backends
* [Architecture Overview](docs/ARCHITECTURE.md) — Three-layer boundaries and repository structure
* [L1 Render Engine Reference](docs/L1_ARCHITECTURE.md) — Rendering pipeline, memory model, and hardware acceleration hook
* [L3 Default Theme Guide](docs/L3_DEFAULT_THEME.md) — Design tokens and widget geometry for the `mcui::kit` default skin
* [Development & Simulation Guide](docs/DEVELOPMENT.md) — Headless CLI, WASM workbench, Docker builds, and device flashing

## License

[MIT License](LICENSE)
