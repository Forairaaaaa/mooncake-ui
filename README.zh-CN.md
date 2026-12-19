[English](README.md) | 中文

# MooncakeUI

**赋予嵌入式 UI 游戏引擎般的创作自由，同时精准掌控每一像素、每一字节、每一帧。**

MooncakeUI 是面向嵌入式设备的 Agent-native C++20 图形引擎与 UI 工具集。它以轻量的 2D 合成引擎为核心，交互框架与控件库按需接入；界面的风格、动效与手感完全由应用定义，从内存分配、渲染管线到屏幕刷新也都能直接针对目标硬件调优。

<p align="center">
  <a href="https://forairaaaaa.github.io/mooncake-ui/">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="https://github.com/user-attachments/assets/05fe8501-6d3c-448f-955a-06f7c112e371">
      <source media="(prefers-color-scheme: light)" srcset="https://github.com/user-attachments/assets/2e9eee73-212a-48e3-ad0c-f293d5e17125">
      <img alt="MooncakeUI 交互示例预览" src="https://github.com/user-attachments/assets/2e9eee73-212a-48e3-ad0c-f293d5e17125" width="960">
    </picture>
  </a>
</p>

<p align="center">
  <a href="https://forairaaaaa.github.io/mooncake-ui/"><strong>在线 WASM 工作台体验（WebGL 2.0 / CPU）</strong></a>
  ·
  <a href="examples/apps">示例源码</a>
</p>

## Agent-native 开发体验

从技术选型到界面实现，AI Agent 可以按需查阅[架构说明](docs/ARCHITECTURE.md)、[API 参考](docs/api/index.md)和内置的 [`mooncake-ui` Skill](skills/mooncake-ui/SKILL.md)，并借助无头模拟器导出的截图、脏区标注与逐帧统计，验证画面效果、重绘范围与渲染工作量。

### 快速了解 MooncakeUI

适用于能读取网页的 AI Agent。

```text
MooncakeUI 适合什么样的嵌入式项目？
举个例子，讲讲它解决了哪些问题，又把哪些决定留给了应用。

https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
```

### 结合现有项目进行技术选型

适用于能读取当前项目代码的 AI Agent。

```text
看看当前项目的代码和硬件约束。相比沿用现有方案，值得引入 MooncakeUI 吗？为什么？
如果需要在实机上验证这个判断，最简单的办法是什么？

只做评估，不修改项目文件。

https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/docs/ARCHITECTURE.md
https://raw.githubusercontent.com/Forairaaaaa/mooncake-ui/main/skills/mooncake-ui/SKILL.md
```

### 安装 Agent Skill

[`mooncake-ui`](skills/mooncake-ui/SKILL.md) 涵盖 API 用法、硬件与内存预算、仿真验证和性能分析，可搭配 [impeccable](https://github.com/pbakaus/impeccable) 等设计技能使用。

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

## 核心特性

* **高效 2D 合成渲染引擎（`mcui::render`）**：支持 O(N) 自动脏区 Diff、O(1) Ping-Pong 显示列表交换，提供整帧刷新、窄脏区 DMA 暂存及异步双条带调度机制。内置 SDF 抗锯齿、多行文本排版、九宫格与 `Alpha8` 蒙版，渲染热路径零隐式堆分配。
* **按需集成的渲染扩展**：提供矢量路径、2.5D 透视网格贴图（`BlitMesh` / `BlitQuad`）、声明式圆角背景模糊（`BackdropBlur`）、模糊与阴影滤镜、运行时 TTF 字体渲染（支持懒校验与单字形降级跳过），以及 QOI / PNG / JPEG / GIF 图像解码。所有扩展默认关闭，仅在显式启用后编入产物，按需控制资源开销。
* **视觉无关的交互框架（`mcui::core`）**：统一管理触摸、按键与旋钮焦点导航，提供模态图层栈、零拷贝快照转场、零堆分配的响应式绑定，以及弹簧与惯性物理机制。不预设视觉样式，不引入布局树，为界面设计保留充分的自由度。
* **轻量化控件集（`mcui::kit`）**：提供单遍 `PageBuilder` 与常用基础控件，简化固定尺寸小屏上的设置页、列表及弹窗开发。无需重型多遍布局引擎，并通过 `CustomCanvas` / `CustomInteractive` 开放底层 L1/L2 能力，兼顾开发效率与定制自由度。
* **可插拔显示后端与开放式扩展接口**：支持 LovyanGFX、M5GFX、OpenGL ES 3.0 / OpenGL 3.3 Core / WebGL 2.0 GPU 后端（`GlesRenderer` 零每帧回读直接重放 `DisplayList`）、Linux DRM/KMS、SDL 及自定义显示后端，通过 `IRasterizer::FinishSurface` 与 `IBlitFillAccelerator` 提供 2D 硬件同步与加速钩子，并支持基于 `StyleHooks` 的自定义绘制覆写。
* **跨平台仿真与可观测性**：无头仿真命令行工具可导出 PNG、脏区标注图和 JSON 统计数据。[在线 WASM 工作台](https://forairaaaaa.github.io/mooncake-ui/)支持拖拽调整分辨率和圆角，以及在 WebGL 2.0 与 CPU 渲染之间实时切换。通过 `TruncatedTextCount`、`IgnoredTransformCount`、`LastTtfDroppedGlyphs` 和 `FrameStats` 等显式诊断指标，辅助构建开发、验证与迭代闭环。
* **多生态集成与宽松开源许可**：兼容 CMake、ESP-IDF 与 PlatformIO 构建生态，库本体及内置依赖均采用 MIT 等宽松开源许可证。

## 文档

* [示例与平台支持](examples/README.md)
* [API 参考索引](docs/api/index.md) — L1 / L2 / L3 与后端公开 C++20 接口速查
* [架构设计总览](docs/ARCHITECTURE.md) — 分层职责、边界与仓库目录结构
* [L1 渲染引擎参考](docs/L1_ARCHITECTURE.md) — 渲染管线、内存模型与硬件加速钩子
* [L3 默认主题规范](docs/L3_DEFAULT_THEME.md) — `mcui::kit` 默认皮肤的 Token 与控件形态
* [开发与仿真指南](docs/DEVELOPMENT.md) — Headless、WASM 工作台、Docker 构建与真机烧录

## License

[MIT License](LICENSE)
