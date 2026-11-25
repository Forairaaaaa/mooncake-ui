# MooncakeUI

> **面向嵌入式的 AI-native、Agent-ready C++20 图形与 UI 工具集**（MIT License）

快速构建好看、流畅、高性能的嵌入式界面——避免裸调底层 GFX 反复造轮子，也远离重型全栈 UI 框架的定制阻力与冗余开销。

## 核心特性

* **三层渐进，无全栈框架负担**：渲染层（`mcui::render`）、交互骨架层（`mcui::core`）、声明式控件层（`mcui::kit`）每层独立可用，不绑架宿主应用架构；核心热路径零隐式堆分配（`-fno-exceptions -fno-rtti`），未用模块由链接器自动裁剪。
* **高性能 2D 合成渲染**：内置帧间自动脏区 Diff、整帧 / 异步双条带 DMA 调度、单精度 SDF 抗锯齿、1/4-bit 烘焙字体、多行排版、九宫格与通用 `Alpha8` 蒙版。
* **按需开启的矢量、特效与媒体**：7 项可选模块默认关闭、零符号残留——支持矢量路径（SVG Path / 渐变 / 虚线）、模糊与阴影滤镜、运行时 TTF 字体，以及 QOI / PNG / JPEG / GIF 解码。
* **全输入交互、动效与声明式控件**：统一支持触摸、实体按键与旋钮手势/焦点环、模态图层栈、页面快照转场、零堆响应式绑定与弹簧/惯性物理动效；内置 Balanced Studio 双主题与 14 个常用及高阶控件（含 `Roller`、`NumberFlow`、`Backdrop` 等）。
* **免改库深度扩展**：可搭配 [LovyanGFX](https://github.com/lovyan03/LovyanGFX) / M5GFX、SDL 或任意自定义渲染后端，通过 `IDisplayBackend`、硬件 2D 加速钩子、`StyleHooks`、`CustomCanvas` 与 `CustomInteractive` 直接承接自定义需求，无需修改库源码。
* **双轨仿真与诊断闭环**：零依赖 Headless 模拟器（导出渲染 PNG、脏区标注图与 JSON 性能诊断）+ 浏览器 WASM 交互工作台，脱离实体板卡即可完成渲染验证与瓶颈定位。
* **Agent-ready 生态（Skills 规划中）**：面向 AI Coding 场景设计，配套 Agent Skills 将覆盖硬件与 2D 加速对接、需求选层组合、性能分析调优、动效节奏配置，以及协同 `$impeccable` 等第三方视觉 Skill 做审美打磨。
* **多生态原生支持 & 宽松协议**：同一仓库原生支持 CMake、ESP-IDF Component 与 PlatformIO Library，库本体与依赖全链路采用 MIT / Apache-2.0 / Zlib 等宽松开源协议。

## 效果展示

> *以下为 Prompt + 实机 / 仿真效果展示位，待补充实际示例与动图。*

| 场景 | Prompt | 效果 |
| :--- | :--- | :--- |
| **场景 1** | `$MooncakeUI ...` | *(待补充截图 / GIF)* |
| **场景 2** | `$MooncakeUI ...` | *(待补充截图 / GIF)* |
| **场景 3** | `$MooncakeUI ...` | *(待补充截图 / GIF)* |

## 文档

* **在线文档与快速开始**：*(即将上线，敬请期待)*
* [架构设计总览](docs/ARCHITECTURE.md) — 三层职责边界、核心能力与目录结构
* [L1 渲染引擎架构](docs/L1_ARCHITECTURE.md) — 渲染管线、内存模型、矢量/特效/媒体与硬件加速钩子
* [设计系统规范](docs/DESIGN_SYSTEM.md) — Balanced Studio 双主题、排版、动效与视觉验收标准
* [开发与仿真指南](docs/DEVELOPMENT.md) — Headless、WASM 工作台、Docker 构建与真机烧录

## License

[MIT License](LICENSE)
