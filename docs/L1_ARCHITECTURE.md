# mooncake-ui L1 渲染层架构设计文档（v1.5 基线）

* **文档状态**：`Current Baseline (v1.5)`（完整反映 Spec 13–25 全部已验收实现）
* **目标模块**：`mcui::render`（L1 渲染引擎层）
* **关联文档**：`docs/ARCHITECTURE.md`（全局三层架构）、`AGENTS.md`（编码与合规红线）、`docs/DESIGN_SYSTEM.md`（Balanced Studio 审美规范）、`docs/specs/archive/13..25-*.md`（历史阶段 Spec 归档）

## 1. 战略定位与五项核心原则

`mcui::render`（L1）是 `mooncake-ui` 的**核心渲染基座**，定位为一套**独立完备、AI 友好、正交可组合的嵌入式 2D 图形渲染引擎**：

* **独立交付**：不引入 L2/L3 时，仅凭 L1 即可构建仪表盘、启动动画、矢量动效、毛玻璃浮层、多行文本卡片、照片/动图查看器与高频自定义界面。
* **提供正交原语而非写死半成品**：通过变换、矢量、着色、混合、通用蒙版、离屏目标与后处理滤镜的正交组合，满足不同硬件与帧率预算。
* **目标硬件聚焦现代彩色 MCU**：面向 ESP32 / ESP32-S3 / ESP32-P4 / RP2350 / STM32H7 等彩色屏平台（RGB565 / 预乘 ARGB8888 / Alpha8，配合内部 SRAM 双条带异步 DMA 与可选 PSRAM），不为 1-bit 单色屏做妥协性裁剪。

### 五项全局工程原则
1. **热路径零隐式堆，初始化与托管便利层显式分域**：每帧录制、`PrepareFrame`、逐条带回放、光栅与 GIF 播放热路径严格 0 隐式堆分配；核心静态库（`libmcui_render.a` / `libmcui_core.a` / `libmcui_kit.a`）在全部 128 种开关组合下维持 0 隐式堆分配符号（`malloc`/`calloc`/`realloc`/`free`/`operator new` 均为 0；编译器为虚析构基类自动生成的 deleting destructor 可能保留未调用的 `operator delete` 引用）；初始化、资产加载与托管便利层（`FrameArena`、`OwnedSurface`、`OwnedPath`、`GifPlayer`）经外部注入的 `IAllocator` 分域分配（默认 `StdHeapAllocator` 以独立 header-only 提供）。
2. **稳定 ID 与值哈希 Diff，杜绝指针解引用与假阳性重绘**：提供作用域稳定整数哈希 `DrawIdGen` 与托管资源自动版本号；`DisplayList::TryPush` 精确区分 `kFull` 与 `kDuplicateId`；`DrawCmdContentEquals` 与 `EqualPaint` 均按值哈希（`paint_hash`、`alpha_mask_hash`、`text_hash`）与存在性比对，绝不解引用上一帧描述符指针，描述符换地址但内容不变仍返回 `RenderStatus::kIdle`。
3. **克制不变量注释**：遵循 `AGENTS.md` §3.1，非 `examples/` 代码禁止废话注释、TODO 与废弃代码，仅允许在非显而易见的数学约定、生命周期边界或硬件同步点旁写 1–2 句可验证不变量说明。
4. **7 开关独立物理裁剪 + 宽松许可白名单**：7 个可选模块均在 CMake、ESP-IDF `Kconfig` 与 PlatformIO（`library.json` + `tools/pio_build.py`）中物理排除未启用源文件，关闭时零符号残留；随库分发的第三方源码逐文件审计并登记于 `third_party/THIRD_PARTY_LICENSES.md`，严格限定在 MIT / Apache-2.0 / BSD / Zlib / Public Domain 白名单内。
5. **硬件 2D / SIMD 务实演进（零膨胀单点同步）**：库本体不引入芯片驱动或平台汇编，仅在 `IRasterizer` 上提供极简单点同步钩子 `FinishSurface(const Surface&)`，供外部以装饰器模式零改库接入同步 SIMD 或异步 2D 外设（PPA / DMA2D / PXP 等）；重型公共异步任务队列与跨脏区延迟调度框架仍坚持在实机端到端收益验证前不引入。

## 2. 六维正交渲染管线与数据流

`mcui::render` 将 2D 绘制抽象为 **6 个正交维度**：

```text
最终画面 = 几何/源  (Rect / RoundRect / Line / Arc / Text / TextLayout / Blit / NineSlice / Path / Image / GIF)
         × 仿射变换 (Matrix2D 栈: Translate / Rotate / Scale / Skew)
         × 着色源   (Paint: Solid / LinearGradient / RadialGradient / ConicGradient / SurfacePattern)
         × 混合模式 (BlendMode: SrcOver / Src / Add / Multiply / Screen / DstIn / SrcIn)
         × 裁剪蒙版 (ClipRect 栈 / Core 通用 Alpha8 蒙版 AlphaMaskDesc)
         × 离屏与后处理 (RenderToSurface + CustomPixelPass / Filter 工具库)
```

```text
+-----------------------------------------------------------------------------+
|  Application / AI / L2 & L3                                                 |
|  Canvas API (ClipGuard 作用域锁: Clip / Layer / Transform / Quality / Mask)  |
|  便利层: IAllocator / FrameArena / OwnedSurface / DrawIdGen / TextLayout     |
+--------------------------------------+--------------------------------------+
                                       | 录制固定容量 DisplayList + 帧内描述符
                                       v
+-----------------------------------------------------------------------------+
|  DisplayList (TryPush 精准诊断) + content_version & 值哈希语义快照           |
+--------------------------------------+--------------------------------------+
                                       | 帧间 Diff (O(N) 稳定快路径 / 蒙版与滤镜传播)
                                       v
+-----------------------------------------------------------------------------+
|  DirtyTracker  -->  Compositor (返回 RenderStatus + FrameStats)              |
|    - kDirectBuffer   : 整帧脏区直写                                          |
|    - kPartialStrip   : 双 SRAM 条带异步 DMA + 窄脏区紧密打包                 |
|    - RenderToSurface : 显式离屏 RenderTarget (自动拦截读写内存别名冲突)       |
+--------------------------------------+--------------------------------------+
                                       | 帧前容量预检 (PrepareFrame) + 遮挡剔除 + 回放
                                       v
+-----------------------------------------------------------------------------+
|  Core Rasterizer + 7 个独立可裁剪可选模块 (128 组合零残留、零隐式堆)          |
|  +------------------+ +------------------+ +----------------+ +-----------+ |
|  | Core Fast 2D     | | MCUI_RENDER_     | | MCUI_RENDER_   | | 4 Codecs  | |
|  | RGB565/Swapped   | | VECTOR           | | EFFECTS        | | QOI / PNG | |
|  | Premul ARGB8888  | | SVG 1.1 / Owned  | | Add/Mul/Screen | | JPEG / GIF| |
|  | Alpha8 / 9-Slice | | Dash & TrimPath  | | DstIn / SrcIn  | | ReadStream| |
|  | TextLayout / Mask| | ConicGradient    | | StackBlur/Pass | | GifPlayer | |
|  |                  | |                  | | DropShadow     | |           | |
|  +------------------+ +------------------+ +----------------+ +-----------+ |
|  | MCUI_RENDER_TTF  : stb_truetype 两阶段收集 + 帧内 Pin LRU + TextTtfN 省略 |
|  +------------------------------------------------------------------------+ |
+--------------------------------------+--------------------------------------+
                                       | BeginFrame / WaitSurfaceReady / Present / EndFrame
                                       v
+-----------------------------------------------------------------------------+
|  IDisplayBackend (M5GfxBackend / Headless / WASM / 自定义高速 DMA 后端)      |
+-----------------------------------------------------------------------------+
```

## 3. Core 基础架构（无可选开关依赖）

### 3.1 多格式 `Surface`、预乘 Alpha 与一次性量化
* **四种像素格式（`types.h`、`surface.h`）**：
  * `kRgb565` / `kRgb565Swapped`（2 B/px）：默认 UI 直出快路径；支持绝对设备坐标 `(x, y)` 4×4 Bayer 有序抖动（量化后再字节交换），消除跨条带与脏区接缝色带。
  * `kArgb8888`（4 B/px）：严格采用**预乘 Alpha（Premultiplied Alpha）**编码，用于透明离屏合成、投影与高精度双线性采样。
  * `kAlpha8`（1 B/px）：单通道覆盖度/蒙版画布，用于通用 `Alpha8` 蒙版、TTF 字形 Atlas 与单通道阴影。
* **安全边界**：区分可写 `Surface` 与只读 `SurfaceView`，统一通过 `ByteRange`/`ByteSpan` 校验内存重叠，在 `RenderToSurface`、解码器与滤镜中拦截读写别名。

### 3.2 分层内存便利层与 L1 稳定 ID
* **`IAllocator` 与 `StdHeapAllocator`（`allocator.h`、`std_allocator.h`）**：支持 `MemoryDomain`（`kDefault`、`kPsramPreferred`、`kPsramRequired`、`kDmaSram`）与对齐请求及宽整数防溢出辅助（`CheckedMulSize`/`CheckedAddSize`）；`StdHeapAllocator` 拒绝无法兑现的 `kPsramRequired`/`kDmaSram` 且不编入核心归档。
* **`FrameArena`（`frame_arena.h`）**：单块有界固定缓冲（外部静态缓冲或经 `IAllocator` 一次性申请），仅接受可平凡析构类型，提供 `Alloc<T>`、`CopyBytes`、`CopyString`、`Checkpoint`/`Rollback`、`PeakBytes` 与由调用方在最后一次回放后显式调用的 `Reset()`。
* **`OwnedSurface`（`owned_surface.h`）**：封装离屏 `Surface` 生命周期与非零递增版本号（`RenderTo` 返回 `kOk` 自动递增，外部裸写可显式 `MarkDirty()`；重建失败保持旧画布完好）。
* **`DrawIdGen` / `DrawIdScopeGuard`（`draw_id.h`）**：纯 32-bit FNV-1a 作用域稳定 ID 生成器，不向上依赖 L2 `WidgetId`，列表增删不影响其他项 ID。

### 3.3 `DisplayList`、确定性脏区与 `Compositor` 调度
* **`DisplayList::TryPush`**：精确区分 `PushStatus::kOk`、`kFull` 与 `kDuplicateId`。
* **`DirtyTracker`**：支持同下标同 ID 的 O(N) 稳定帧快路径；当普通图元携带非空 `dirty_hint` 且仅局部内容变更时可采用 `dirty_hint`；当 `dirty_hint` 为空、命令类型为矢量/TTF/后处理（`UsesCompleteBounds`），或 `content_version`/`blend_mode`/`dither`/`alpha_mask` 变更时强制触发完整新旧包围盒脏区及双向滤镜传播。
* **`Compositor` 帧前预检**：历史表溢出（`curr.Count() > prev_cmd_capacity`）、`PrepareFrame` 矢量/TTF scratch 耗尽或 Effects 块预检失败均在**首个 `BeginFrame`/`Present` 前**返回 `RenderStatus::kScratchExhausted`（0 硬件调用、0 半帧污染）。
* **遮挡剔除与异步条带**：`Covers()` 仅在不透明、`kSrcOver`/`kSrc`、无 `Alpha8` 蒙版且完全覆盖脏区时生效；`kPartialStrip` 对窄脏区紧密打包，直达单次 `pushImageDMA` 并按底层缓冲首地址同步。

### 3.4 通用 `Alpha8` 蒙版、变换栈、九宫格与多行排版
* **Core 通用 `Alpha8` 蒙版（`AlphaMaskDesc`、`Canvas::SetAlphaMask`）**：
  * 描述符归属调用方/`FrameArena`，挂载于 `DrawCmd` 顶层（`alpha_mask` + 64 位 `alpha_mask_hash`）；`ClipGuard` 为轻量状态快照，须与 `canvas.ExitClipScope(guard)` 显式成对调用以恢复裁剪、变换与蒙版状态。
  * 适用于全部常规图元、贴图、TTF 与矢量路径；`Canvas::Clear` 始终忽略蒙版；蒙版激活时自动关闭 `Covers()` 与 `DrawTranslatedSurface` 的 RGB565 直拷快路径。
  * 统一像素语义：先得预乘源 `S_raw`，再按蒙版覆盖度 `m`（界外为 `0`）缩放得 `S = Scale(S_raw, m)`；`kSrcOver`（及 `kAdd`/`kMultiply`/`kScreen`）界外不改 `dst` 且录制期与蒙版矩形求交；`kSrc`/`kDstIn`/`kSrcIn` 不与蒙版矩形求交，界外或 `m == 0` 处精确清零目标。
* **2D 仿射变换与原子九宫格**：8 层 `Matrix2D` 变换栈（`Canvas::PushTransform` / `PopTransform`，由 `EnterClipScope`/`ExitClipScope` 保存并锁定深度）；`BlitSubSurface` 与原子 `BlitNineSlice`（整组槽位/ID/矩阵预检、目标小于 insets 之和按比例折算、格内双线性 `EdgeMode::kClamp` 消除透明接缝暗线）。
  * **`Canvas::PushTransform` 作用范围契约**：
    * **受变换栈影响**：`BlitSurface`、`BlitSubSurface`、`BlitTransform`、`BlitNineSlice`、`AlphaMaskTransform`、`FillPath` / `StrokePath`（`MCUI_RENDER_VECTOR`）、以及 `CustomPixelPass` 作用域边界（`MCUI_RENDER_EFFECTS`）。
    * **不受变换栈影响（维持屏幕/设备坐标）**：基础几何（`Clear`、`FillRect`、`RoundRect`、`Line`、`Arc`）、文字（`Text`、`TextTtf` / `TextTtfN`）、整数位图与静态蒙版（`Blit`、`AlphaMask`）、以及裁剪与通用蒙版位置（`SetClip`、`PushClip`、`EnterClipScope`、`SetAlphaMask` 的 `AlphaMaskDesc::origin`）。
* **多行排版 `TextLayout`（`text_layout.h`、`text_layout.cc`）**：零堆支持 `kLeft`/`kCenter`/`kRight` 对齐、显式 `\n`、按词与超宽码点自动折行、`max_lines` 与 `"..."` 省略号；位图字体按 UTF-8 码点安全分段输出至多条 `Canvas::Text`（突破 24 字节单条上限）。
* **单遍顺序流 `ReadStream`（`stream.h`）**：零堆、无异常只读流接口与 `MemoryReadStream` 适配器，配合内部有界预读缓冲 `BufferedStreamReader` 实现短读累计、返回值越界防护与显式 `CodecStatus::kIoError`，严格支持 `seek == nullptr`。

### 3.5 外部 2D 硬件加速免改库扩展契约（`IRasterizer::FinishSurface`）
* **极简同步钩子与 5 处精确边界**：`IRasterizer` 提供默认空实现 `virtual void FinishSurface(const Surface&) {}`（与 `IDisplayBackend::WaitSurfaceReady` 对称）。`Compositor` 与 `RenderToSurface` 在全部 5 处写后读/呈现边界调用之：① `DrawTile` 末尾（`Present` 之前，覆盖 `kDirectBuffer`/`kPartialStrip`/Effects 普通瓦片）；② `EffectsPlan::RenderTile` 执行 `kCustomPass` 且在 `CopyPixels` 之前；③ `EffectsPlan::RenderTile` 借出 `center` 之前；④ `RenderToSurface` Effects 激活分支普通瓦片结束前；⑤ `RenderToSurface` 无 Effects 直出分支结束前。`kIdle` 与 `PrepareFrame`/`EffectsPlan::Prepare` 预检失败保证 0 调用。
* **五元组视图匹配与三方 Cache/所有权责任**：视图等价按 `(BytesData(), width, height, EffectiveStrideBytes(), format)` 判定，允许对无待完成工作的视图做 O(1) 幂等空完成；跨重叠视图冲突访问前须先完成原提交视图；未完成必要 D-Cache Invalidate 时不得跳过。光栅侧负责启动 2D DMA 前的源/旧目标可见性与纯覆盖目标旧脏缓存行防回写，并在 `FinishSurface` 完成等待与 Invalidate；显示后端在 `Present`/`WaitSurfaceReady` 负责显示 DMA 可见性与条带归还；调用方负责入口画布独占可写所有权（`clear=false` 须保证旧底图 CPU 可读）。
* **外部装饰器规范与强后置条件**：装饰器须按值固定容量入队（严禁保存 `&cmd` 指针，因清屏路径传入栈临时 `DrawCmd`）、转发 `PrepareFrame`、回退 `SoftwareRasterizer` 前先对同一 `target` 调用 `FinishSurface` 维持严格保序、不得对派生 `SubSurface` 或 Effects 双平面盲目按 Cache Line 向上取整做 DMA/Cache 操作；`CustomPixelPass` 不经 `IRasterizer::Draw`，若回调使用硬件须在返回前自行同步。`void FinishSurface` 冻结提交后强后置条件：正常返回即代表像素正确、CPU 可读且硬件访问已结束，不可恢复半写故障不得静默放行至 `Present`。

## 4. 七大独立可裁剪扩展模块

| 模块开关 | 源码与第三方依赖（许可） | 核心机制与关键不变量 |
| :--- | :--- | :--- |
| **`MCUI_RENDER_VECTOR`** | `vector_path.cc`、`vector_rasterizer.cc`（纯 MIT 原创） | 单精度 `float` 8× 子扫描线覆盖度光栅器；`PathBuilder::AddSvgPath` 完整 SVG 1.1（含 `A/a` 4 组合 `<=90°` 三次曲线拆分，语法错原子回滚不污染 `Overflowed()`）与托管 `OwnedPath`；外置 `StrokePattern`（`Dash` + `TrimPath`，局部空间弧长、闭合跨零连续接缝、`kMaxDashIntervals = 4096`、`PrepareFrame` 与 `Draw` 共用切分器实现 1 B 精确 `VectorScratch` 边界）；`Paint` 支持纯色/线性/径向/`ConicGradient`（零扫角优先于中心点、正负扫角、Bayer 抖动）/Pattern |
| **`MCUI_RENDER_EFFECTS`** | `effects.cc`（纯 MIT 原创） | 扩展 `kAdd`/`kMultiply`/`kScreen`/`kDstIn`/`kSrcIn`；零堆 `FilterStackBlur`、`FilterColorMatrix`、绝对坐标 `FilterNoiseOverlay`、显式离屏零扩边 `FilterDropShadow`（支持正/负/超界偏移、`kAlpha8`/`kArgb8888` 源与三方不重叠校验）；`Canvas::CustomPixelPass`（只读快照 + 中心输出隔离、O(1) `validate_only` 预检、二维扩边切块与 `RenderToSurface(clear=false)` 旧底图快照保护） |
| **`MCUI_RENDER_TTF`** | `ttf_font.cc`、`third_party/stb/stb_truetype.h`（MIT/PD） | 两阶段收集 + 帧内 Pin LRU `TtfGlyphCache` 与全接管 `TtfScratch`；显式长度 `Canvas::TextTtfN` + `trailing_ellipsis_dots` 零拷贝支持多行排版省略号，且最终 `.` 强制进入 `PrepareTtfText` Pin 校验；与 `VECTOR` 同开时支持 `BuildGlyphPath` |
| **`MCUI_RENDER_CODEC_QOI`** | `codec_qoi.cc`（纯 MIT 原创） | `ProbeQoi`、`DecodeQoiToSurface`（三格式 + Bayer 抖动）、`DecodeQoiStream` 逐行流式解码 |
| **`MCUI_RENDER_CODEC_PNG`** | `codec_png.cc`、`third_party/pngdec/`（Apache-2.0 + Zlib） | 内存缓冲与零 `seek` 单遍 `ReadStream` 双重载，逐 chunk 校验 CRC32，隔行 PNG 返回 `kUnsupportedFormat` |
| **`MCUI_RENDER_CODEC_JPEG`** | `codec_jpeg.cc`、`third_party/jpegdec/`（Apache-2.0） | 内存缓冲与零 `seek` 单遍 `ReadStream` 双重载，支持 `1/1`、`1/2`、`1/4`、`1/8` 缩解码与 Progressive `1/8` 缩略图 |
| **`MCUI_RENDER_CODEC_GIF`** | `codec_gif.cc`、`third_party/animatedgif/`（Apache-2.0，锁定 SHA `17a6a2e`） | 精简 LZW RAW 行内核 + 自有 L1 合成器（严禁 `GIFPlayer.h` 与 `malloc`）；支持 GCT/LCT、透明跳写、4-pass 交错、Disposal 0/1/2/3 与宽整数 `delay_ms`（保留 `0`）；四段式容量查询（`GifDisposalBackupBytes = GifCanvasBytes + width × height`）、两阶段原子提交防半帧与播放热路径 0 分配 `GifPlayer` |

## 5. 三生态裁剪、实测 ABI 与性能基线（v1.4）

* **三生态统一裁剪**：CMake（`MCUI_RENDER_*`）、ESP-IDF（`CONFIG_MCUI_RENDER_*`）与 PlatformIO（`library.json` 默认排除 7 模块源码 + `tools/pio_build.py` 按 `CPPDEFINES` 动态追加源码/头路径/`Z_SOLO`+`Z_PREFIX`）均已验证 7 开关物理隔离，**128/128 种开关组合**归档零禁用符号残留、零隐式堆符号。
* **头文件宏兼容**：公开头文件统一采用 `#if MCUI_RENDER_*`，同时兼容未定义、`-DMACRO`、`-DMACRO=1` 与 PlatformIO `-DMACRO=0`。

### 实测 `sizeof(DrawCmd)`（v1.4）

| 平台架构 | ALL OFF | 仅 VECTOR | ALL ON |
| :--- | ---: | ---: | ---: |
| arm64（64 位） | 120 B | 168 B | 168 B |
| wasm32（32 位） | 104 B | 144 B | 144 B |
| ESP32 Xtensa（32 位） | 104 B | 144 B | 144 B |

### ESP-IDF 5.4 `esp32`（无 PSRAM）体积与真机实测参考

* **Flash（`.flash.text + .flash.rodata`）**：ALL OFF **153,308 B**，ALL ON **269,868 B**；静态 RAM（`.data + .bss`）各配置均为 **10,820 B**（增量 **0 B**）。
* **M5Stack Core2（ESP32 普通 SPI 屏，内部 SRAM 双条带）**：
  * 基础 L3 设置界面：**48.3–50.4 FPS**，单帧 **1.3–2.8 ms**；
  * L3 设置界面 + `72×24` GIF 动图并发播放：**43.4–43.7 FPS**，单帧中位数 **3.76 ms**，剩余内部 RAM **214 KiB**；
  * 160 MHz `96×96` 离屏 `ConicGradient`（含 `atan2f`）相对纯色增量：**+4.79 ms/帧**。
* **M5Stack Tab5（ESP32-P4 360 MHz，200 MHz 32 MB PSRAM，1280×720 MIPI-DSI，零改库 PPA 装饰器 `examples/tab5_ppa_benchmark/`，13/13 契约自检 + 12/12 基准全绿、360 帧热路径 0 分配）**：
  * `fill_heavy`（`strict_exact`，逐字一致）：全刷 **4.19×**（55.6 → 13.3 ms），脏区 **4.12×**（18.4 → 4.5 ms，**67.5 FPS**）；
  * `srm_transform` 正交旋转（`strict_exact`，逐字一致）：全刷 **7.44×**（68.4 → 9.2 ms），脏区 **9.10×**（38.6 → 4.2 ms，**133.7 FPS**）；
  * `blit_blend`（`experimental_approx`，max 1/1/1 LSB）：全刷 **4.85×**（120.7 → 24.9 ms），脏区 **7.70×**（74.9 → 9.7 ms，**50.2 FPS**）；
  * `srm_transform` 双线性缩放（`experimental_approx`，max 1/1/1 LSB）：全刷 **78.68×**（1,044.2 → 13.3 ms），脏区 **100.98×**（1,018.1 → 10.1 ms，**54.3 FPS**）；
  * `mixed_ui_effects` 脏区绕过（`strict_exact`，逐字一致）：**338.9 FPS**，剩余 PSRAM **19.5 MB**、内部 SRAM **545 KB**。

## 6. L1 演进归档索引（Spec 13–25）

| Spec | 主题 | 归档路径 |
| :--- | :--- | :--- |
| Spec 13 | 多格式 `Surface`、`Matrix2D`、`content_version`、`RenderToSurface` | `docs/specs/archive/13-l1-v2-foundation.md` |
| Spec 14 | 纯 MIT 有界矢量路径引擎（`MCUI_RENDER_VECTOR`） | `docs/specs/archive/14-l1-vector-engine.md` |
| Spec 15 | 扩展混合模式、内置滤镜与 `CustomPixelPass`（`MCUI_RENDER_EFFECTS`） | `docs/specs/archive/15-l1-effects-blend.md` |
| Spec 16 | 运行时 TTF 字体与 QOI/PNG/JPEG 解码（`MCUI_RENDER_TTF`/`CODEC_*`） | `docs/specs/archive/16-l1-ttf-codecs.md` |
| Spec 17 | 分层内存便利层、`DrawIdGen` 与原子 `BlitNineSlice` | `docs/specs/archive/17-l1-ergonomics-nineslice.md` |
| Spec 18 | 单遍 `ReadStream`、流式 PNG/JPEG 与 GIF 动图解码（`MCUI_RENDER_CODEC_GIF`） | `docs/specs/archive/18-l1-readstream-gif.md` |
| Spec 19 | SVG 1.1 `AddSvgPath`、`OwnedPath`、`StrokePattern` 与 `ConicGradient` | `docs/specs/archive/19-l1-vector-expressiveness.md` |
| Spec 20 | Core 通用 `Alpha8` 蒙版、多行 `TextLayout` 与 `FilterDropShadow` | `docs/specs/archive/20-l1-mask-textlayout-shadow.md` |
| Spec 21 | 纯 L1 多分辨率综合展示与三路校验套件（`l1_showcase`） | `docs/specs/archive/21-l1-showcase.md` |
| Spec 22 | L1 光栅热路径低复杂度提速优化（无除法 `/255`、32 位 StackBlur、矢量扫描线步进与可选 PSRAM Effects） | `docs/specs/archive/22-l1-hotpath-optimization.md` |
| Spec 23 | L1 2D 硬件加速免改库扩展同步契约（`IRasterizer::FinishSurface` 5 处边界、三方 Cache 契约与可证伪延迟光栅单测） | `docs/specs/archive/23-l1-hw2d-extension-hook.md` |
| Spec 24 | M5Stack Tab5（ESP32-P4）零改库 PPA 硬件加速与 PSRAM 对比测试示例（`examples/tab5_ppa_benchmark/`） | `docs/specs/archive/24-tab5-ppa-benchmark-example.md` |
| Spec 25 | L1 `DrawArc` 逐行环带区间优化（466×466 细圆弧 15.2×–16.3× 提速、逐像素一致）与示例帧时拆解 | `docs/specs/archive/25-l1-arc-scanline-optimization.md` |
