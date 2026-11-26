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
  <a href="README.md">English</a> | 简体中文
</p>

面向嵌入式的 AI-native、Agent-ready C++20 图形与 UI 工具集。

## 核心特性

* **三层独立可用**：渲染层、交互骨架层、声明式控件层可按需单独引入，不绑定宿主应用架构；热路径零隐式堆分配，避免裸写 GFX 造轮子与重型框架的冗余开销。
* **2D 合成渲染**：内置自动脏区 Diff、整帧 / 异步双条带 DMA 调度、SDF 抗锯齿、多行排版、九宫格与通用蒙版。
* **可选扩展按需开启**：矢量路径、模糊与阴影滤镜、运行时 TTF 与主流图片/动图解码默认关闭，启用时才编入产物。
* **多输入交互与物理动效**：统一处理触摸、按键与旋钮焦点环，内置模态图层栈、页面转场、响应式绑定及弹簧/惯性动效。
* **免改库扩展**：搭配 LovyanGFX、SDL 或任意自定义渲染后端，开放硬件 2D 加速钩子、样式覆写与降层绘制接口。
* **宿主机仿真与诊断**：零依赖 Headless 模拟器导出渲染图、脏区图与 JSON 诊断，配合浏览器 WASM 工作台，脱离硬件完成验证与调优。
* **Agent-ready Skills**：内置 [`mooncake-ui`](skills/mooncake-ui/SKILL.md) 跨 Agent 技能包，覆盖硬件与加速对接、选层组合、性能调优、渲染技巧、仿真验证，以及协同 `$impeccable` 等第三方视觉 Skill。
* **多生态与宽松协议**：支持 CMake、ESP-IDF 与 PlatformIO，库本体与依赖均采用宽松开源协议。

## AI Agent 快速上手

安装仓库内置的 [`mooncake-ui`](skills/mooncake-ui/SKILL.md) 技能包：

```sh
npx skills add Forairaaaaa/mooncake-ui --skill mooncake-ui
```

## 文档

* [API 参考索引](docs/api/index.md) — L1 / L2 / L3 与后端公开 C++20 接口速查
* [架构设计总览](docs/ARCHITECTURE.md) — 三层职责边界与目录结构
* [L1 渲染引擎参考](docs/L1_ARCHITECTURE.md) — 渲染管线、内存模型与硬件加速钩子
* [L3 默认主题规范](docs/L3_DEFAULT_THEME.md) — `mcui::kit` 默认皮肤的 Token 与控件形态
* [开发与仿真指南](docs/DEVELOPMENT.md) — Headless、WASM 工作台、Docker 构建与真机烧录

## License

[MIT License](LICENSE)
