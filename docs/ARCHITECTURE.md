# mooncake-ui 架构设计文档（v0.1 基线）

> 面向单片机（MCU）的**三层渐进式 C++20 图形与 UI 库**（Progressive Layered Graphics & UI Library）。本文档反映当前已验收的 **v0.1 基线**实际架构与接口边界；历史阶段 Spec 归档于 `docs/specs/archive/`。

## 1. 核心理念：MCU 优先、做“分层库”不做“全家桶框架”

* **每层独立可用**：高频仪表、简单界面只链接 L1 渲染器即可交付；需要交互、焦点与数据绑定时引入 L2 骨架；需要快速拼装多页通用 UI 时叠加 L3 控件库。应用架构（状态机、Mooncake、MVVM 等）完全留给用户。
* **复用底层 GFX 生态，而非重复造轮子**：`mooncake-ui` 不替代 [LovyanGFX](https://github.com/lovyan03/LovyanGFX) / M5GFX 的板级驱动生态位，而是作为它们之上的统一上层渲染器——默认通过 `M5GfxBackend` 开箱即用，同时允许应用工程按需覆写高速 `IDisplayBackend`（如异步 QSPI DMA + TE 同步）。
* **AI Coding 友好**：遵守 [AGENTS.md](../AGENTS.md) 的 Spec-Driven 流程、Google C++20（`-fno-exceptions -fno-rtti`）、非 `examples/` 零注释与核心层零动态堆分配红线，配套 Headless + WASM 双轨仿真闭环。
* **全链路宽松协议**：库本体为 **MIT License**，不引入任何 GPL / LGPL / AGPL 代码。

## 2. 三层架构总览

严格单向依赖：**`mcui::kit` → `mcui::core` → `mcui::render` → `HAL / Backend`**。

```text
+-----------------------------------------------------------------------+
|  User Application Architecture (裸状态机 / Mooncake / MVVM 由用户决定) |
+-------------------+---------------------------+-----------------------+
                    | 直接手绘/极致性能          | 定制交互/绑定          | 声明式拼页
                    v                           v                       v
+-----------------------------------------------------------------------+
|  L3  mcui::kit : 可组合 UI 库与声明式页面层                            |
|      - Theme Token + 可替换 StyleHooks                                 |
|      - 单遍栈式 PageBuilder (VStack/HStack/ZStack/Card/Spacer)         |
|      - 控件集 (Label/Divider/ProgressBar/ProgressArc/Button/Switch/    |
|        Slider) + CustomCanvas 降层逃生舱                               |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L2  mcui::core : Headless 控件骨架与响应式基础层 (零视觉样式)         |
|      - 编译期 WidgetId + IdStack / HitRegistry & FocusManager          |
|      - 触摸 + 实体键 + 旋钮统一输入与 GestureRecognizer                |
|      - 侵入式零堆分配 Observable<T> & Binding<T>                       |
|      - SpringState / ScrollState / UiStateStore (空闲休眠判定)         |
|      - Headless Behaviors (Clickable / Toggleable / Range)             |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L1  mcui::render : 统一上层 2D 合成渲染器 (无 UI 概念)                |
|      - 固定 Arena DisplayList (帧内 ID 唯一) + DirtyTracker 自动 Diff  |
|      - 双模式调度: kDirectBuffer (整帧脏区) / kPartialStrip (双条带)   |
|      - 通用 IMaskSpanProvider / 硬件对齐 / Z-order 不透明遮挡剔除      |
|      - 单精度 SDF 抗锯齿 SoftwareRasterizer / BitmapFont (1/4-bit) /   |
|        kAlphaMask (1/4/8-bit 着色蒙版图标) / Canvas 作用域裁剪栈       |
+-----------------------------------------------------------------------+
                      | BeginFrame / WaitSurfaceReady / Present / EndFrame
                      v
+-----------------------------------------------------------------------+
|  HAL / Backends : 可插拔显示与双轨仿真后端                             |
|      - backends/m5gfx/    : C++20 Concepts 通用 M5GFX/LovyanGFX 适配   |
|      - backends/headless/ : 零依赖 CLI (PNG + 脏区图 + JSON 诊断)      |
|      - backends/wasm/     : RGBA8888 + ChannelBus + 原生 Web Component |
+-----------------------------------------------------------------------+
```

## 3. 各层已验收核心能力（v0.1 基线）

### 3.1 L1：`mcui::render`
* **基础类型与掩码（`types.h`、`surface.h`）**：`Rect`、`Point`、`Size`、`Color`（RGB565 / RGB565Swapped）、`DisplayCaps`、通用行跨度掩码 `IMaskSpanProvider`、非拥有 `Surface`。
* **指令流与确定性脏区（`draw_cmd.h`、`display_list.h`、`dirty_tracker.h`）**：支持 `kFillRect`、`kRoundRect`、`kLine`、`kArc`、`kText`、`kBlit`、`kAlphaMask`；`DisplayList` 拒绝重复 `id`；`DirtyTracker` 支持内容 Diff、重叠指令顺序交换检测、`dirty_hint`、确定性合并与 `AlignTo` 对齐后二次去重叠。
* **光栅与字体（`font.h`、`rasterizer.h`、`software_rasterizer.h`、`canvas.h`）**：单精度 `float` SDF 抗锯齿（`RoundRect` 含中段快路径、`Line`、`Arc`）、1/4-bit 抗锯齿 `BitmapFont`（二分查找 + UTF-8 解码）、1/4/8-bit 着色蒙版 `kAlphaMask`；`Canvas` 内置固定深度作用域裁剪栈（`PushClip`/`PopClip`）。
* **合成调度与异步 DMA（`display_backend.h`、`compositor.h`）**：支持 `kDirectBuffer` 与 `kPartialStrip` 双模式并保证逐字节一致；`BeginFrame` / `WaitSurfaceReady` / `Present` / `EndFrame` 支持双内部 SRAM 条带异步 DMA 流水线且零源缓冲踩踏；不透明全覆盖指令自动跳过下层绘制与清底。

### 3.2 L2：`mcui::core`
* **标识与响应式（`id.h`、`observable.h`）**：编译期 FNV-1a `WidgetId` + `IdStack`；侵入式双向链表 `Observable<T>`（支持嵌套通知与回调内自析构安全）及通用 `Binding<T>`（桥接 `Observable`、指针或回调）。
* **全硬件输入、命中与焦点（`input.h`、`gesture.h`、`hit_test.h`、`focus.h`）**：覆盖触摸、实体按键与旋钮，`GestureRecognizer` 识别点击/长按进度/拖拽/滑动/四向边缘滑；`HitRegistry` + `FocusManager` 同时服务触屏与纯按键设备。
* **动效与 Headless 行为（`animator.h`、`state_store.h`、`behaviors.h`）**：数值稳定的 `SpringState`（含矩阵快速幂大步长收敛）与 `ScrollState`（惯性阻尼 + 越界回弹），`UiStateStore::HasActiveAnimations()` 驱动空闲休眠；`UpdateClickable`（含长按确认）、`UpdateToggleable`、`UpdateRange` 纯逻辑行为原语。

### 3.3 L3：`mcui::kit`
* **主题与可插拔样式（`theme.h`、`style.h`）**：值语义 `Theme` Token + `StyleHooks` 单控件绘制函数覆写钩子。
* **声明式构建器（`builder.h`）**：单遍零堆分配 `PageBuilder`（`VStack`、`HStack`、`ZStack`、`Card`、`Spacer`），内置 7 个精简 MCU 控件、`prev_hits` 遮挡过滤与 `CustomCanvas` 降层逃生舱（自动锁定裁剪上限并恢复图层/裁剪）。

## 4. 生态打包与目录结构

同一仓库支持 **CMake**（`mcui::render`/`mcui::core`/`mcui::kit`）、**ESP-IDF Component**（`idf_component.yml` + `Kconfig` 裁剪）与 **PlatformIO Library**（`library.json`）：

```text
mooncake-ui/
├── README.md                     # 仓库概览与快速开始
├── AGENTS.md                     # 编码 Agent 硬约束
├── CMakeLists.txt                # 双模式: ESP-IDF 组件注册 + PC/WASM CMake Target
├── CMakePresets.json             # headless / wasm 预设
├── idf_component.yml             # ESP-IDF 组件清单
├── Kconfig                       # ESP-IDF L2/L3 裁剪开关
├── library.json                  # PlatformIO 库清单
├── docs/
│   ├── ARCHITECTURE.md           # 本文档 (v0.1 现行基线)
│   ├── DEVELOPMENT.md            # 本机测试、WASM、OrbStack Docker 与烧录指南
│   ├── SPEC_PROTOCOL.md          # 跨模型 Spec 协作协议
│   └── specs/
│       └── archive/              # 已 Accepted 的历史阶段 Spec (01–07)
├── include/mooncake_ui/          # render/ (10), core/ (9), kit/ (3)
├── src/                          # render/ (7), core/ (8), kit/ (3)
├── backends/                     # m5gfx/, headless/, wasm/
├── docker/                       # 统一 ESP-IDF v5.4 + PlatformIO Docker 环境
├── tools/                        # setup_emsdk.sh, dev_shell.sh, flash_host.sh, asset_baker/
├── examples/                     # l1_basic_dial, l1_wasm_dial, l2_headless_panel,
│                                 # l3_settings_demo, esp_idf_m5unified, pio_m5unified
└── tests/unit/                   # 11 组零依赖单元测试
```
