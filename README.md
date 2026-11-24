# mooncake-ui

> 面向单片机（MCU）的**三层渐进式 C++20 图形与 UI 库**（MIT License）。

`mooncake-ui` 不替代 [LovyanGFX](https://github.com/lovyan03/LovyanGFX) / M5GFX 等底层 GFX 库的板级生态位，也不像 LVGL 那样强加整套应用框架；它按**三层严格单向依赖**组织，做到**每层独立可用、零动态堆分配、AI Coding 友好**，把应用架构（状态机、Mooncake、MVVM 等）留给用户。

## 三层架构速览

| 层级 | Target | 定位 | 独立适用场景 |
| :--- | :--- | :--- | :--- |
| **L1 渲染层** | `mcui::render` | 统一上层 2D 合成渲染器（自动脏区 Diff、整帧/双条带双模式、单精度 SDF 抗锯齿、1/4-bit 烘焙字体、1/4/8-bit 着色蒙版图标、通用行掩码裁剪、异步双条带 DMA 同步） | 表盘、仪表、示波器、高频动效、极简自定义页面 |
| **L2 骨架层** | `mcui::core` | Headless 交互与响应式基础层（`WidgetId`/`IdStack`、侵入式零堆 `Observable<T>` & `Binding<T>`、触摸/实体键/旋钮手势与焦点环、弹簧/滚动状态槽与空闲休眠、Headless 行为原语） | 自定义交互控件、对接宿主自己的 MVVM 或状态机 |
| **L3 UI 层** | `mcui::kit` | 可组合声明式 UI 库（`Theme` Token、可替换 `StyleHooks`、单遍栈式 `PageBuilder`、精简 MCU 控件集与 `CustomCanvas` 降层逃生舱） | 设置页、列表、弹窗、多页通用应用 |

* **实机基线（M5Stack Core2，ESP32 普通 SPI 屏，同步内部 SRAM 条带模式）**：**48.3–50.4 FPS**，单帧渲染 **1.3–2.8 ms**。
* **多生态打包**：同一仓库原生支持 **CMake**、**ESP-IDF Component**（`idf_component.yml` + `Kconfig` 裁剪）与 **PlatformIO Library**（`library.json`）。
* **双轨仿真**：零依赖 `headless` CLI（PNG + 脏区图 + JSON 诊断）与项目内隔离 Emscripten 的可扩展 `wasm` 网页工作台（`<mcui-screen>` + `<mcui-devtools>`）。

## 快速开始

### 1. 本机编译与单元测试（零外部依赖）

```sh
cmake --preset headless
cmake --build --preset headless
ctest --preset headless --output-on-failure
```

### 2. 在项目中使用

* **ESP-IDF**：将本仓库放入 `components/` 或 `EXTRA_COMPONENT_DIRS`，通过 `Kconfig` 按需裁剪 L2/L3，配合 `backends/m5gfx/m5gfx_backend.h` 或自定义 `IDisplayBackend` 使用（见 `examples/esp_idf_m5unified/`）。
* **PlatformIO**：在 `platformio.ini` 的 `lib_deps` 中引用本仓库并启用 `-std=gnu++20`（见 `examples/pio_m5unified/`）。
* **CMake**：通过 `add_subdirectory(mooncake-ui)` 按需链接 `mcui::render`、`mcui::core` 或 `mcui::kit`。

## 核心文档

* [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — v1.6 基线架构设计（三层职责、核心机制与目录结构）
* [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) — 本机测试、WASM 仿真工作台、OrbStack Docker 构建与真机烧录指南
* [AGENTS.md](AGENTS.md) — 面向编码 Agent 的硬约束（Google C++20、非 `examples/` 零注释、零堆分配、MIT 协议）
* [docs/SPEC_PROTOCOL.md](docs/SPEC_PROTOCOL.md) — 跨模型 Spec-Driven 协作与验收协议

## License

[MIT License](LICENSE)
