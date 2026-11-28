[English](README.md) | 中文

# MooncakeUI

面向嵌入式设备的 Agent-native C++20 图形引擎与 UI 开发工具集。

## Agent-native 开发体验

从架构理解、技术选型到界面实现与仿真验证，MooncakeUI 提供面向 AI Agent 的文档与工程技能，让 Agent 更准确地理解框架能力，并参与完整的嵌入式 UI 开发流程。

### 快速了解 MooncakeUI

将以下提示词交给任意支持网页读取的 AI Agent，快速提炼框架的设计取舍、实际价值与适用边界。

```text
阅读以下 MooncakeUI 文档：

- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md

从嵌入式开发者的视角，简要说明：

- **核心定位**：它是什么，解决什么问题？
- **架构选层**：各层的职责与适用场景。
- **设计价值**：如何兼顾渲染效率、视觉自由度与资源控制？
- **Agent-native**：如何支持设计、实现与仿真验证闭环？
- **适用边界**：什么情况下值得使用，什么情况下不适合？

最后用一小段话给出整体评价，提炼 MooncakeUI 的核心差异化价值，而非重复上述功能。

每项仅用 1～2 句话回答，全文控制在 400 字以内。

聚焦设计取舍与实际工程价值，不罗列 API，不展开实现细节。仅阅读上述文件，无需遍历仓库或源码，不推测文档未明确说明的能力。
```

### 结合现有项目进行技术选型

将以下提示词交给能够访问当前项目仓库的编码 Agent，结合实际工程约束，评估 MooncakeUI 的集成价值与实施路径。

```text
阅读以下 MooncakeUI 文档：

- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/api/index.md
- https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md

结合当前项目的硬件平台、显示驱动、资源约束与 UI 实现，给出简明的集成评估：

- **项目适配度**：MooncakeUI 与当前项目需求的契合程度。
- **集成机会**：最多推荐 2 个具体模块，说明现有问题、推荐层级与预期收益。
- **实施建议**：给出最小可行的集成路径。
- **工程风险**：指出最关键的资源约束与迁移风险。

最后用一小段话给出综合选型结论：是否值得引入、最主要的决策依据，以及当前最值得执行的下一步行动。如果收益不明确，直接说明不建议引入或需要进一步验证。

全文控制在 500 字以内，不复述框架介绍，不输出完整迁移代码，不修改项目文件。

仅在必要时查阅相关 API 或专题文档，不进行全量扫描。不强行推荐引入，不虚构 API 或性能数据。
```

### 安装 Agent Skill，进入工程实践

安装项目内置的 [`mooncake-ui`](skills/mooncake-ui/SKILL.md) 技能包，为编码 Agent 提供面向 MooncakeUI 的完整工程工作流，覆盖硬件约束与内存预算分析、架构选层、视觉与动效实现、API 准确调用、模拟器验证及性能调优。

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

让 Agent 不仅能够生成 UI 代码，还能在明确的工程约束下完成设计、实现、验证与迭代。

## 核心特性

以高效 2D 合成为基础，提供灵活的视觉与动效定制能力，结合 Agent-native 工作流与模拟器验证闭环，满足嵌入式界面的个性化设计与开发需求。

* **高效 2D 合成渲染引擎（`mcui::render`）**：支持 O(N) 自动脏区 Diff、O(1) Ping-Pong 显示列表交换，提供整帧刷新、窄脏区 DMA 暂存及异步双条带调度机制。内置 SDF 抗锯齿、多行文本排版、九宫格与 `Alpha8` 蒙版，渲染热路径零隐式堆分配。
* **按需集成的渲染扩展**：提供矢量路径、模糊与阴影滤镜、运行时 TTF 字体渲染（支持懒校验与单字形降级跳过），以及 QOI / PNG / JPEG / GIF 图像解码。所有扩展默认关闭，仅在显式启用后编入产物，按需控制资源开销。
* **视觉无关的交互框架（`mcui::core`）**：统一管理触摸、按键与旋钮焦点导航，提供模态图层栈、零拷贝快照转场、零堆分配的响应式绑定，以及弹簧与惯性物理机制。不预设视觉样式，不引入布局树，为界面设计保留充分的自由度。
* **轻量化控件集（`mcui::kit`）**：提供单遍 `PageBuilder` 与常用基础控件，简化固定尺寸小屏上的设置页、列表及弹窗开发。无需重型多遍布局引擎，并通过 `CustomCanvas` / `CustomInteractive` 开放底层 L1/L2 能力，兼顾开发效率与定制自由度。
* **可插拔显示后端与开放式扩展接口**：支持 LovyanGFX、M5GFX、SDL 及自定义显示后端，通过 `IRasterizer::FinishSurface` 与 `IBlitFillAccelerator` 提供 2D 硬件同步与加速钩子，并支持基于 `StyleHooks` 的自定义绘制覆写。
* **跨平台仿真与可观测性**：提供零依赖的 `HeadlessBackend` 与基于浏览器的 `WasmBackend` 工作台，支持渲染结果 PNG、脏区标注图及 JSON 统计数据导出。通过 `TruncatedTextCount`、`IgnoredTransformCount`、`LastTtfDroppedGlyphs` 和 `FrameStats` 等显式诊断指标，辅助构建开发、验证与迭代闭环。
* **多生态集成与宽松开源许可**：兼容 CMake、ESP-IDF 与 PlatformIO 构建生态，库本体及内置依赖均采用 MIT 等宽松开源许可证。

## 文档

* [API 参考索引](docs/api/index.md) — L1 / L2 / L3 与后端公开 C++20 接口速查
* [架构设计总览](docs/ARCHITECTURE.md) — 分层职责、边界与仓库目录结构
* [L1 渲染引擎参考](docs/L1_ARCHITECTURE.md) — 渲染管线、内存模型与硬件加速钩子
* [L3 默认主题规范](docs/L3_DEFAULT_THEME.md) — `mcui::kit` 默认皮肤的 Token 与控件形态
* [开发与仿真指南](docs/DEVELOPMENT.md) — Headless、WASM 工作台、Docker 构建与真机烧录

## License

[MIT License](LICENSE)
