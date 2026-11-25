# mooncake-ui 架构设计文档（v1.8 基线）

> 面向单片机（MCU）的**三层渐进式 C++20 图形与 UI 库**（Progressive Layered Graphics & UI Library）。本文档反映当前已验收的 **v1.8 基线**实际架构与接口边界（L1 v1.5 能力、L2/L3 垂直升级、横向加固、L3 高阶组件扩展与 C152 实战加固 Spec 01–31 收官）；设计规范见 `docs/DESIGN_SYSTEM.md`，L1 渲染引擎深度架构见 `docs/L1_ARCHITECTURE.md`，历史阶段 Spec 归档于 `docs/specs/archive/`。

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
|      - Balanced Studio 双主题 (RGB565 无色偏) + StyleHooks + 零堆诊断  |
|      - 单遍栈式 PageBuilder (VStack/HStack/ZStack/Card/ScrollView +    |
|        min_z_layer 模态隔离 / AlphaMaskDesc 通用蒙版 / 可选毛玻璃)     |
|      - L3 专属 KitStateStore (高阶组件状态自包含，不向 L2 渗透)        |
|      - 控件集 (Label/Image/Backdrop/Divider/ProgressBar/ProgressArc/   |
|        Icon/ListItem/Button/SegmentedControl/Switch/Slider/Roller/     |
|        NumberFlow)                                                     |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L2  mcui::core : Headless 控件骨架与响应式基础层 (零视觉样式)         |
|      - 编译期 WidgetId + IdStack / HitRegistry & Focus (支持模态隔离)  |
|      - 零堆 LayerStack (嵌套模态焦点恢复链 / 外点关闭) & 快照转场原语  |
|      - 触摸 + 实体键 + 旋钮统一输入与 GestureRecognizer (32位回绕安全) |
|      - 侵入式零堆分配 Observable<T> & Binding<T>                       |
|      - SpringState / ScrollState / UiStateStore / Headless Behaviors   |
+-----------------------------------------------------------------------+
                                    | 依赖
                                    v
+-----------------------------------------------------------------------+
|  L1  mcui::render : 统一上层 2D 合成渲染器 (无 UI 概念)                |
|      - 固定 Arena DisplayList + O(N) 稳定帧 DirtyTracker 自动 Diff     |
|      - 双模式调度: kDirectBuffer / kPartialStrip (对齐切块+紧密打包)   |
|      - 通用 IMaskSpanProvider / 硬件契约校验 / Z-order 不透明遮挡剔除  |
|      - 单精度 SDF 抗锯齿 / BitmapFont (1/4-bit) / AlphaMaskAsset       |
|        (1/4/8-bit 着色蒙版) / Canvas 作用域裁剪深度锁 (ClipGuard)      |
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

## 3. 各层已验收核心能力（v1.8 基线）

### 3.1 L1：`mcui::render`
* **多格式缓冲、分层内存、顺序流与稳定 ID（`types.h`、`matrix.h`、`surface.h`、`stream.h`、`allocator.h`、`std_allocator.h`、`frame_arena.h`、`owned_surface.h`、`draw_id.h`）**：支持 `kRgb565`/`kRgb565Swapped`/`kArgb8888`（预乘 Alpha）/`kAlpha8` 四格式字节步长 `Surface` 与只读 `SurfaceView`（含 `ByteRange`/`ByteSpan` 重叠校验）、Core 通用蒙版描述符 `AlphaMaskDesc`、2D 仿射变换矩阵 `Matrix2D`、通用行跨度掩码 `IMaskSpanProvider`、零堆单遍顺序流 `ReadStream`/`MemoryReadStream`；提供分域抽象 `IAllocator`（默认堆实现 `StdHeapAllocator` 独立于核心库）、单块有界 `FrameArena`（平凡析构 + `Checkpoint`/`Rollback`）、自动版本号托管画布 `OwnedSurface` 与 L1 作用域稳定 ID 生成器 `DrawIdGen`/`DrawIdScopeGuard`。
* **指令流、资源版本、九宫格与确定性脏区（`draw_cmd.h`、`display_list.h`、`dirty_tracker.h`）**：支持 `kFillRect`、`kRoundRect`、`kLine`、`kArc`、`kText`、`kBlit`、`kAlphaMask`、`kBlitSurface`（含 `BlitSubSurface`、原子 `BlitNineSlice` 与 `EdgeMode::kClamp` 格内双线性夹紧），以及可选矢量指令 `kFillPath`/`kStrokePath`、后处理指令 `kCustomPass` 与运行时 TTF 指令 `kTtfText`（含显式长度 `TextTtfN` 与零拷贝末尾省略号 Pin）；顶层 `DrawCmd` 统一承载 `AlphaMaskDesc*` + `alpha_mask_hash`，`EqualPaint` 与 `DrawCmdContentEquals` 均按值哈希与存在性比对（描述符换地址内容不变返回 `kIdle`）；`DisplayList::TryPush` 精确区分 `kFull` 与 `kDuplicateId`；支持 `content_version` 同址更新刷新、`BlendMode`、`SampleMode` 与绝对坐标 4×4 Bayer 有序抖动；`DirtyTracker` 支持同下标同 ID 的 O(N) 稳定帧快路径、蒙版变更完整脏区与 `kCustomPass` 正向双向脏区传播，`Compositor` 在首个 `BeginFrame`/`Present` 前完成历史表容量预检。
* **光栅、变换栈、通用蒙版与多行排版（`font.h`、`text_layout.h`、`rasterizer.h`、`software_rasterizer.h`、`canvas.h`）**：单精度 `float` SDF 抗锯齿（含 RGB565/Swapped 不透明无描边 `DrawRoundRect` 行内保守实心跨度无损快路径）、1/4-bit `BitmapFont`、1/4/8-bit `AlphaMaskAsset`、多格式预乘合成与仿射双线性采样；Core `TextLayout` 提供零堆多行对齐、折行、`max_lines`、UTF-8 码点安全分段与省略号（并支持 TTF 排版）；`Canvas` 内置固定深度裁剪栈 + 8 层变换栈（覆盖范围契约详见 `docs/L1_ARCHITECTURE.md`）+ `QualityHint` + Core 通用 `Alpha8` 蒙版（激活时自动关闭 `Covers()` 与 RGB565 直拷快路径、`Clear` 忽略蒙版、全图元统一预乘后缩放语义），由 `ClipGuard` 统一锁定与恢复。
* **可选有界矢量路径引擎（`MCUI_RENDER_VECTOR`，`vector.h`、`vector_path.cc`、`vector_rasterizer.cc`）**：默认关闭（物理排除源文件、零符号开销）；开启后提供纯 MIT 零堆分配单精度 `float` 8× 子扫描线覆盖度光栅器（含双反向交点等价快速积分、先判定局部环绕/奇偶再积分，支持 `PathBuilder`/`PathView`、原子化 SVG 1.1 `AddSvgPath`（含 `A/a` 4 组合 `<=90°` 三次曲线拆分）与托管 `OwnedPath`、`FillPath`（`kNonZero`/`kEvenOdd`）、`StrokePath`（Cap/Join/Miter 及外置 `StrokePattern` 虚线/`TrimPath`）、`Paint`（纯色/线性/径向/`ConicGradient` 扫掠渐变/SurfacePattern + 绝对坐标 Bayer 抖动）），直出覆盖度至四类目标格式；通过 `IRasterizer::PrepareFrame` 与 `DrawVector` 同步对齐可见宽度（交入 `cmd.bounds`），在首个 `BeginFrame`/`Present` 前完成精确容量预检（超限返回 `kScratchExhausted`）。
* **可选高阶混合与像素后处理（`MCUI_RENDER_EFFECTS`，`effects.h`、`effects.cc`）**：默认关闭（物理排除源文件、零符号开销，独立于 `MCUI_RENDER_VECTOR`）；开启后扩展 `kAdd`/`kMultiply`/`kScreen`/`kDstIn`/`kSrcIn` 混合模式，提供内置零堆滤镜工具库（`FilterStackBlur`、`FilterColorMatrix`、绝对坐标 `FilterNoiseOverlay`、显式离屏零扩边 `FilterDropShadow` 与 `EffectsPassStackBlur`）以及 `Canvas::CustomPixelPass`（只读输入快照 + 中心输出隔离、帧前 O(1) `validate_only` 最大块预检 + 单遍执行、二维扩边切块、DMA 中心区紧密打包与 `RenderToSurface(clear=false)` 旧底图快照保护）。
* **可选运行时 TTF 字体与独立图片/动图解码（`MCUI_RENDER_TTF` / `MCUI_RENDER_CODEC_QOI` / `PNG` / `JPEG` / `GIF`，`ttf.h`、`codecs.h`、`ttf_font.cc`、`codec_*.cc`）**：五个媒体开关与 `VECTOR`/`EFFECTS` 共 7 个开关彼此独立且默认关闭（128 种组合零符号残留、零堆分配）；TTF 基于 `stb_truetype`（MIT/PD）实现两阶段收集 + 帧内 Pin LRU `TtfGlyphCache` 与全接管 `TtfScratch`（与 `MCUI_RENDER_VECTOR` 同开时支持 `BuildGlyphPath` 轮廓转矢量路径）；静态图解码器（纯 MIT `QOI`、Apache-2.0+Zlib `PNGdec`、Apache-2.0 `JPEGDEC`）均支持直解至 `Surface`（RGB565/Swapped/预乘 ARGB8888 + Bayer 抖动）与顺序逐行流式解码，其中 `PNG`/`JPEG` 额外支持零 `seek` 单遍 `ReadStream` 重载及零 scratch 轻量读头接口 `ProbePngHeader`/`ProbeJpegHeader`（保留原 `ProbePng`/`ProbeJpeg` 严格全流校验语义）；`GIF` 基于锁定 SHA `17a6a2e` 的 Apache-2.0 `AnimatedGIF` 精简 LZW 内核 + 自有 L1 合成器，提供四段式容量查询、严格 Disposal 3 与两阶段原子提交防半帧、零堆 `GifDecoder` 与热路径 0 分配托管 `GifPlayer`。
* **合成调度、离屏渲染、2D 加速同步与异步 DMA（`display_backend.h`、`rasterizer.h`、`compositor.h`）**：支持 `kDirectBuffer`、`kPartialStrip`（对齐切块 + 窄脏区紧密打包直达单次 `pushImageDMA`）与显式离屏 `RenderToSurface`（自动拦截读写内存别名冲突）；`IRasterizer::FinishSurface` 在全部 5 处写后读/呈现边界提供免改库 2D 硬件加速同步钩子；`RenderFrame` 返回显式 `RenderStatus`（`kOk`/`kIdle`/`kInvalidConfig`/`kScratchExhausted`）与 `replayed_pixels`；严格遮挡剔除并支持 7 项 CMake/Kconfig/PlatformIO 模块化按需裁剪。

### 3.2 L2：`mcui::core`
* **标识与响应式（`id.h`、`observable.h`）**：编译期 FNV-1a `WidgetId` + `IdStack`；侵入式双向链表 `Observable<T>`（支持嵌套通知与回调内自析构安全）及通用 `Binding<T>`（桥接 `Observable`、指针或回调）。
* **全硬件输入、命中、焦点与图层栈（`input.h`、`gesture.h`、`hit_test.h`、`focus.h`、`layer_stack.h`）**：覆盖触摸、实体按键与旋钮，`GestureRecognizer` 支持 32 位时间戳自然回绕、倒退防御与 `Tick()` 单槽长按完成优先输出；`HitRegistry` 与 `FocusManager` 支持 `min_z_layer` 模态隔离过滤；零堆 `LayerStack` 管理严格递增 `z_layer` 多层级（主页面/模态弹窗/Toast）、维护嵌套模态 `saved_focus_layer_id` 焦点恢复链与上层持焦保护，并提供按下/抬起双点校验的 `ShouldDismissTopModal`。
* **动效、快照转场与 Headless 行为（`animator.h`、`transition.h`、`state_store.h`、`behaviors.h`）**：数值稳定的 `SpringState`（含矩阵快速幂大步长收敛）与 `ScrollState`（惯性阻尼 + 越界回弹），`UiStateStore::HasActiveAnimations()` 驱动空闲休眠；零堆零拷贝 `SnapshotTransition` 基于调用方 `SurfaceView` 与 L1 `ClipGuard`/`BlitSurface`/`BlitTransform` 提供 7 种页面转场（`kNone`/`kFade`/`kSlide*`/`kScaleFade`）；`UpdateClickable`（区分 `PressSource`、失焦自动取消按键长按）、`UpdateToggleable`、`UpdateRange`（支持可选 `hit_bounds` 解耦可见起拖区与完整逻辑轨道值域、拖拽归属防串动）。

### 3.3 L3：`mcui::kit`
* **设计系统、双主题与可选 TTF/九宫格皮肤（`theme.h`、`style.h`、`docs/DESIGN_SYSTEM.md`）**：Balanced Studio 中性设计体系（RGB565 无色偏 `DefaultDarkTheme` Studio Graphite 与 `DefaultLightTheme` Studio Paper、`on_accent`、`caption_font`、`card_background` 九宫格皮肤，`MotionMode`，以及 `#if MCUI_RENDER_TTF` 可选 `title_ttf`/`body_ttf`/`caption_ttf` 字体与字号，关开关零符号残留）+ `StyleHooks` 单控件绘制函数覆写钩子（覆盖全部基础与高阶控件）。
* **声明式构建器与高阶组件扩展（`builder.h`、`state_store.h`、`roller.h`、`number_flow.h`）**：单遍 `PageBuilder`（`VStack`、`HStack`、`ZStack`、`Card`（含 `NineSliceSurface` 实例/主题皮肤与 `content_mask`）、`ScrollView`（含 `content_mask` 与独立滚动条裁剪隔离）、`Spacer`），内置 `Label`（多行折行、`\n`/`\r\n`、对齐、`max_lines`、省略号、自动算高与三路字体统一解除 24B 截断）/`Image`（`SurfaceView` 四种 `ImageFit` 模式、`src_rect`、不透明度、`content_version`、父变换感知的快慢分流）/`Backdrop`（`#if MCUI_RENDER_EFFECTS` 单位父变换单遍 `EffectsPassStackBlur` 毛玻璃，关开关或非单位变换自动退化为 `FillRect`，ALL OFF 零 Effects 符号残留）/`Divider`/`ProgressBar`/`ProgressArc`/`Icon`/`ListItem`/`Button`（`kPrimary`/`kSecondary` 全圆角胶囊）/`SegmentedControl`（灰槽浮起胶囊）/`Switch`/`Slider` 及独立翻译单元可按需裁剪的高阶组件 `Roller`（惯性拖滚、自动吸附、首尾循环、点按/按键/旋钮步进）与 `NumberFlow`（按位权逐位滚槽、错峰动画、等宽数字槽与三路字体支持）共 14 个控件；提供 L3 专属托管状态表 `KitStateStore`（默认堆 + 可选 `IAllocator`，支持 `props.state` 覆盖与无状态静态降级，零 L2 渗透）；支持 `PageContext::min_z_layer` 对接 L2 `LayerStack` 模态阻断与按压/滚拖清理、栈上 RAII 作用域覆写（`WithTheme`、`WithStyles`、`WithAlphaMask`、`WithAccent`、`WithRadius`、`WithMotion`）、整页/局部/单控件三级可选弹簧动画、`PageDiagnostics` 诊断、`ScrollView` 视口裁剪/离屏双剔除/触摸惯性拖滚/按键旋钮焦点自动滚入，以及基于 `ClipGuard` 隔离的 `CustomCanvas` 与一等公民自定义交互控件入口 `CustomInteractive`。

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
│   ├── ARCHITECTURE.md           # 本文档 (现行三层架构基线)
│   ├── L1_ARCHITECTURE.md        # L1 渲染引擎深度架构手册 (v1.5 基线，含 Spec 13–25)
│   ├── DESIGN_SYSTEM.md          # Balanced Studio 审美规范与 Impeccable 视觉验收规矩
│   ├── DEVELOPMENT.md            # 本机测试、WASM、OrbStack Docker 与烧录指南
│   ├── SPEC_PROTOCOL.md          # 跨模型 Spec 协作协议
│   └── specs/
│       └── archive/              # 已 Accepted 的历史阶段 Spec (01–31)
├── include/mooncake_ui/          # render/ (23), core/ (11), kit/ (6)
├── src/                          # render/ (22), core/ (10), kit/ (6 + kit_internal.h)
├── third_party/                  # stb/ (MIT/PD), pngdec/ (Apache-2.0+Zlib), jpegdec/ & animatedgif/ (Apache-2.0) + 逐文件许可清单
├── backends/                     # m5gfx/, headless/, wasm/
├── docker/                       # 统一 ESP-IDF v5.4 + PlatformIO Docker 环境
├── tools/                        # setup_emsdk.sh, dev_shell.sh, flash_host.sh, pio_build.py,
│                                 # asset_baker/ (bake_font.py, bake_icon.py)
├── examples/                     # shared/, l1_basic_dial, l1_nineslice_demo, l1_vector_diagnostics,
│                                 # l1_effects_showcase, l1_media_showcase, l1_showcase, l1_showcase_esp_idf,
│                                 # tab5_ppa_benchmark, l1_wasm_dial, l2_headless_panel, l3_settings_demo,
│                                 # l3_widgets_showcase, esp_idf_m5unified, pio_m5unified
└── tests/unit/                   # 17 组零依赖 C++ 单测（含 ergonomics、layer_transition 与可选 vector/effects/ttf/codecs）+ Python 资产烘焙单测
```
