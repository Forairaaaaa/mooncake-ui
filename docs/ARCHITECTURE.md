# mooncake-ui 架构总览

`mooncake-ui` 是面向现代彩色单片机（MCU）的**三层渐进式 C++20 图形与 UI 库**（MIT License，`-fno-exceptions -fno-rtti`）。

* **公开 API 参考**：[`docs/api/index.md`](api/index.md)
* **L1 渲染引擎深度参考**：[`docs/L1_ARCHITECTURE.md`](L1_ARCHITECTURE.md)
* **L3 默认主题规范（仅约束 `mcui::kit` 默认皮肤）**：[`docs/L3_DEFAULT_THEME.md`](L3_DEFAULT_THEME.md)
* **构建、仿真与烧录指南**：[`docs/DEVELOPMENT.md`](DEVELOPMENT.md)
* **历史演进归档**：[`docs/specs/archive/`](specs/archive/)

## 1. 核心理念：分层库，而非全家桶框架

* **每层独立可用**：高频表盘、仪表或自定义动效只需链接 L1 渲染层即可交付；需要自定义交互、焦点与响应式绑定时叠加 L2 骨架层；需要声明式快速拼装多页设置、列表与弹窗时引入 L3 控件层。宿主应用架构（裸状态机、Mooncake、MVVM 等）完全由调用方决定。
* **复用底层 GFX 生态**：不替代 [LovyanGFX](https://github.com/lovyan03/LovyanGFX) / M5GFX 的板级总线与面板驱动，而是作为其上的统一 2D 合成与 UI 层——开箱支持 `M5GfxBackend`，并允许宿主按需覆写高速 `IDisplayBackend`（如内部 SRAM 双条带异步 DMA + TE 同步）或通过 `IRasterizer::FinishSurface` 零改库接入 2D 硬件加速。
* **务实分层内存模型**：
  * **L1 / L2 热路径零隐式堆分配**：每帧录制、脏区 Diff、光栅与解码播放热路径、输入手势与 `Observable<T>` 通知链路严禁隐式堆分配；`libmcui_render.a` 与 `libmcui_core.a` 不直接链接默认堆分配符号。初始化与托管便利层经调用方显式注入的 `IAllocator` 分域分配。
  * **L3 复杂组件状态自包含**：`mcui::kit` 高阶组件（如 `Roller`、`NumberFlow`）优先保障交互与视觉表现，通过 L3 专属 `KitStateStore`（支持默认堆或可选 `IAllocator`）管理自身状态，不向 L2 渗透；资源受限项目按需不调用对应控件即可由链接器裁剪。
* **宽松许可与可裁剪性**：库本体与随库分发的第三方源码严格限定于 MIT / Apache-2.0 / BSD / Zlib / Public Domain；7 个 L1 扩展模块默认关闭并物理排除源文件，关闭时零符号残留。

## 2. 三层架构与依赖红线

依赖方向严格单向：**`mcui::kit` → `mcui::core` → `mcui::render` → `HAL / Backend`**。

```text
+-----------------------------------------------------------------------+
|  User Application Architecture (裸状态机 / Mooncake / MVVM 由用户决定) |
+-------------------+---------------------------+-----------------------+
                    | 高频表盘 / 自定义动效      | 定制交互 / 响应式绑定  | 声明式拼页
                    v                           v                       v
+-----------------------------------------------------------------------+
|  L3  mcui::kit : 声明式控件库与可替换默认主题                           |
|      - 单遍栈式 PageBuilder (VStack / HStack / ZStack / Card /         |
|        ScrollView / Spacer) + 作用域覆写 (WithTheme / WithStyles 等)   |
|      - 14 个控件 + StyleHooks 局部换肤 + CustomCanvas / CustomInteractive |
|      - L3 专属 KitStateStore (高阶组件状态自包含，零 L2 渗透)           |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L2  mcui::core : Headless 交互骨架与响应式基础层（零视觉样式）         |
|      - WidgetId / IdStack / HitRegistry / FocusManager (支持模态隔离)   |
|      - 零堆 LayerStack (嵌套模态焦点恢复链 / 外点关闭) & SnapshotTransition |
|      - 触摸 + 实体键 + 旋钮统一输入与 GestureRecognizer                |
|      - 侵入式零堆 Observable<T> / Binding<T>                           |
|      - SpringState / ScrollState / UiStateStore / Headless Behaviors   |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L1  mcui::render : 独立 2D 合成渲染引擎（无任何 UI 概念）              |
|      - DisplayList + O(N) 确定性 DirtyTracker + Z-order 遮挡剔除       |
|      - kDirectBuffer / kPartialStrip (异步双条带 DMA) / RenderToSurface|
|      - 多格式 Surface / SDF 抗锯齿 / 变换栈 / 通用 Alpha8 蒙版 / 排版   |
|      - 7 个独立可选扩展 (Vector / Effects / TTF / QOI / PNG / JPEG / GIF)|
+-----------------------------------------------------------------------+
                      | BeginFrame / WaitSurfaceReady / Present / EndFrame
                      v
+-----------------------------------------------------------------------+
|  HAL / Backends : 可插拔显示与双轨仿真后端                             |
|      - backends/m5gfx/    : C++20 Concepts 通用 M5GFX/LovyanGFX 适配   |
|      - backends/headless/ : 零依赖 CLI (PNG + 脏区图 + JSON 诊断)      |
|      - backends/wasm/     : RGBA8888 + ChannelBus + 浏览器交互工作台    |
+-----------------------------------------------------------------------+
```

### 选层决策规则

* **仅用 L1（`mcui::render`）**：高频表盘、自定义动效、音频频谱、极简启动页与全定制视觉界面。
* **L2 + L1（`mcui::core` + `mcui::render`）**：需要手势、焦点环、惯性滚动、模态栈或响应式绑定，但外观完全定制。
* **L3（`mcui::kit`）**：设置页、列表、表单、弹窗、多页通用应用；局部高频自定义区域通过 `CustomCanvas` / `CustomInteractive` 降层回 L1/L2。

## 3. 各层职责边界速览

### 3.1 L1：`mcui::render`
不引入任何 `Widget`、手势或业务状态概念，负责确定性 2D 合成与光栅化：
* **基础渲染管线**：四格式 `Surface`/`SurfaceView`（`kRgb565`、`kRgb565Swapped`、预乘 `kArgb8888`、`kAlpha8`）、固定容量 `DisplayList`、O(N) 稳定帧 `DirtyTracker`、`kDirectBuffer`/`kPartialStrip`/`RenderToSurface` 三种调度路径，以及 `IMaskSpanProvider` 圆屏行掩码与 `IRasterizer::FinishSurface` 2D 硬件加速同步钩子。
* **Core 绘制与便利层**：单精度 SDF 抗锯齿图元（含 RGB565 不透明无描边圆角矩形行内保守实心快路径）、1/4-bit `BitmapFont` 与零堆多行 `TextLayout`、1/4/8-bit `AlphaMaskAsset`、8 层 `Matrix2D` 变换栈、原子 `BlitNineSlice`、Core 通用 `Alpha8` 蒙版，以及 `IAllocator`/`FrameArena`/`OwnedSurface`/`DrawIdGen`/`ReadStream`。
* **7 个默认关闭的可选扩展**：`MCUI_RENDER_VECTOR`（有界 8× 子扫描线矢量引擎与 SVG 1.1）、`MCUI_RENDER_EFFECTS`（高阶混合、滤镜与 `CustomPixelPass`）、`MCUI_RENDER_TTF`（运行时 TTF + LRU 缓存）、以及 `QOI` / `PNG` / `JPEG` / `GIF` 四个独立解码器（`PNG`/`JPEG` 支持单遍 `ReadStream` 与零 scratch 轻量读头 `Probe*Header`）。
* 详细管线、变换栈覆盖矩阵、ABI 与真机实测基线见 [`docs/L1_ARCHITECTURE.md`](L1_ARCHITECTURE.md)。

### 3.2 L2：`mcui::core`
零视觉样式的 Headless 交互骨架，与具体渲染外观完全解耦：
* **标识与响应式（`id.h`、`observable.h`）**：编译期 FNV-1a `WidgetId` + `IdStack`；侵入式双向链表 `Observable<T>`（支持嵌套通知与回调内自析构安全）及通用 `Binding<T>`。
* **多输入、命中、焦点与图层栈（`input.h`、`gesture.h`、`hit_test.h`、`focus.h`、`layer_stack.h`）**：统一处理触摸、实体按键与旋钮；`GestureRecognizer` 支持 32 位时间戳回绕防御与 `Tick()` 单槽长按完成优先输出；`HitRegistry`、`FocusManager` 与零堆 `LayerStack` 协同实现 `min_z_layer` 模态隔离、嵌套模态焦点恢复链与外点关闭校验。
* **动效、转场与 Headless 行为（`animator.h`、`transition.h`、`state_store.h`、`behaviors.h`）**：数值稳定的 `SpringState` 与 `ScrollState`（`UiStateStore::HasActiveAnimations()` 驱动空闲休眠）；零堆零拷贝 `SnapshotTransition`（7 种页面转场）；`UpdateClickable`、`UpdateToggleable` 与 `UpdateRange`（支持可选 `hit_bounds` 解耦可见起拖区与完整逻辑轨道值域）。

### 3.3 L3：`mcui::kit`
基于 L1 + L2 组合的可换肤声明式 UI 层，严禁绕过下层公共接口或向 L2 渗透专属状态：
* **声明式布局与作用域（`builder.h`）**：单遍 `PageBuilder`（`VStack`、`HStack`、`ZStack`、`Card`、`ScrollView`、`Spacer`），支持 `min_z_layer` 模态隔离、RAII 局部样式/蒙版/动效作用域覆写（`WithTheme`、`WithStyles`、`WithAlphaMask`、`WithAccent`、`WithRadius`、`WithMotion`）、`PageDiagnostics` 零堆诊断，以及 `CustomCanvas` / `CustomInteractive` 降层入口。
* **控件与状态管理（`roller.h`、`number_flow.h`、`state_store.h`）**：内置 14 个控件（`Label`、`Image`、`Backdrop`、`Divider`、`ProgressBar`、`ProgressArc`、`Icon`、`ListItem`、`Button`、`SegmentedControl`、`Switch`、`Slider`、`Roller`、`NumberFlow`），其中 `Roller` 与 `NumberFlow` 位于独立翻译单元按需链接，状态由 L3 专属 `KitStateStore` 托管。
* **可替换默认皮肤（`theme.h`、`style.h`）**：内置默认暗/亮中性主题与 `StyleHooks` 单控件绘制覆写钩子（支持可选 TTF 字体与九宫格卡片皮肤）；默认皮肤的 Token 与视觉规格见 [`docs/L3_DEFAULT_THEME.md`](L3_DEFAULT_THEME.md)。

## 4. 生态打包与目录结构

同一仓库支持 **CMake**（`mcui::render` / `mcui::core` / `mcui::kit`）、**ESP-IDF Component**（`idf_component.yml` + `Kconfig` 裁剪）与 **PlatformIO Library**（`library.json` + `tools/pio_build.py`）：

```text
mooncake-ui/
├── README.md                     # 仓库概览与特性速览
├── AGENTS.md                     # 编码 Agent 规范与硬红线
├── CMakeLists.txt                # 双模式: ESP-IDF 组件注册 + PC/WASM CMake Target
├── CMakePresets.json             # headless / wasm 预设
├── idf_component.yml             # ESP-IDF 组件清单
├── Kconfig                       # ESP-IDF 分层与 7 模块裁剪开关
├── library.json                  # PlatformIO 库清单
├── docs/
│   ├── ARCHITECTURE.md           # 本文档（全局三层架构总览）
│   ├── L1_ARCHITECTURE.md        # L1 渲染引擎深度参考手册
│   ├── L3_DEFAULT_THEME.md       # L3 默认主题皮肤规范（仅约束 mcui::kit 默认样式）
│   ├── DEVELOPMENT.md            # 本机测试、WASM、Docker 与真机烧录指南
│   ├── SPEC_PROTOCOL.md          # 跨模型 Spec 协作协议
│   ├── api/                      # 公开 C++20 API 参考（可复用至文档站点与 Agent Skill）
│   └── specs/archive/            # 已验收的历史阶段 Spec 归档
├── include/mooncake_ui/          # render/、core/、kit/ 公开头文件
├── src/                          # render/、core/、kit/ 核心实现
├── third_party/                  # 宽松协议第三方内核（stb / pngdec / jpegdec / animatedgif）与逐文件许可清单
├── backends/                     # m5gfx/、headless/、wasm/ 通用显示与仿真后端
├── docker/                       # 统一 ESP-IDF + PlatformIO Docker 构建环境
├── tools/                        # emsdk / dev_shell / flash_host / pio_build / asset_baker
├── examples/                     # L1 / L2 / L3 无头、WASM、ESP-IDF、PlatformIO 与 Tab5 PPA 示例
└── tests/unit/                   # 零依赖 C++ 单元测试与 Python 工具测试
```
