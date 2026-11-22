# mooncake-ui L1 渲染层框架架构设计文档（v2 定稿蓝图）

* **文档状态**：`Approved Blueprint (Rev 2)`（已吸收跨模型架构评审全部 P0/P1 裁决）
* **目标模块**：`mcui::render`（L1 渲染引擎层）
* **关联基线**：`docs/ARCHITECTURE.md`（v0.6 已验收基线）、`AGENTS.md`

---

## 1. 战略定位与设计边界

### 1.1 核心定位
L1（`mcui::render`）是 `mooncake-ui` 的**最核心基座**，目标是成为一套**独立完备、AI 友好、正交可组合的 2D 嵌入式图形渲染引擎**：
* **独立交付绝大多数应用**：即使完全不引入 L2/L3，开发者或 AI 仅凭 L1 就能高效构建 Splash Screen、仪表盘、矢量动效、毛玻璃浮层、粒子系统、照片/图表查看器与创意交互界面；L2/L3 只是架设在 L1 之上的便捷交互与控件堆砌。
* **提供“工具与原语”，不做写死的“半成品特效”**：不把毛玻璃、辉光、阴影、形变写死成特化控件，而是提供**正交的底层渲染能力**（变换、矢量、着色、混合、离屏目标、像素后处理），让 AI 根据具体画面目标和帧率预算自由组合。

### 1.2 目标硬件与明确非目标
* **主战场锁定现代彩色 MCU**：ESP32 / ESP32-S3 / ESP32-P4 / RP2350 / STM32H7 等具备充裕 Flash（4–16 MB）、内部 SRAM（含双条带异步 DMA）及可选 PSRAM 的彩色屏幕平台（RGB565 / 预乘 ARGB8888 / Alpha8）。
* **明确非目标（主动舍弃的包袱）**：
  * **不再为 1-bit 单色屏（如 SSD1306）或极低 RAM 8/16 位 MCU 做妥协性裁剪**——优先把彩色屏的画质、表达力、易用性与性能做到极致。
  * **严守许可白名单与零隐式分配**：第三方轮子必须按**实际编入的源码文件头**逐一审计，严格限定在 **MIT / Apache-2.0 / BSD / Zlib / Public Domain** 白名单内（绝不以仓库首页标签代替文件级审计；例如含 FTL 文件的原版 PlutoVG 不纳入默认分发）。所有可选模块均支持 CMake / ESP-IDF Kconfig / PlatformIO 真正排除源文件，按需裁剪。

---

## 2. 架构总览：六维正交渲染管线

借鉴 [Skia 2D 管线模型](https://arxiv.org/html/2603.23696v2) 与 2D 游戏引擎（Offscreen RenderTarget + BlendMode + Post-Process Pass）的成熟架构，`mcui::render` v2 将绘制能力抽象为 **6 个正交维度**：

```text
最终画面 = 几何/源  (Rect / RoundRect / Line / Arc / Path / Text / Image / AlphaMask)
         × 仿射变换 (Matrix2D 栈: Translate / Rotate / Scale / Skew)
         × 着色源   (Paint: Solid / LinearGradient / RadialGradient / SurfacePattern)
         × 混合模式 (BlendMode: SrcOver / Src / Add / Multiply / Screen / DstIn / SrcIn)
         × 裁剪蒙版 (ClipRect 栈 / Alpha8 覆盖度蒙版)
         × 离屏与后处理 (Offscreen Surface + CustomPixelPass / Filter 工具库)
```

### 2.1 数据流与显式状态返回

```text
+-----------------------------------------------------------------------------+
|  Application / AI / L2 & L3                                                 |
|  Canvas API (统一 StateGuard 作用域锁: Clip / Layer / Transform / Quality)  |
+--------------------------------------+--------------------------------------+
                                       | 录制单条紧凑 DisplayList + 帧内描述符 Arena
                                       v
+-----------------------------------------------------------------------------+
|  DisplayList (固定容量) + Resource Identity & content_version 语义快照      |
+--------------------------------------+--------------------------------------+
                                       | 帧间 Diff (版本/变换/双向滤镜传播)
                                       v
+-----------------------------------------------------------------------------+
|  DirtyTracker  -->  Compositor (返回 RenderStatus + 诊断 FrameStats)        |
|    - 模式 1: kDirectBuffer (整帧脏区直写)                                   |
|    - 模式 2: kPartialStrip (双 SRAM 条带异步 DMA + 窄脏区紧密打包)          |
|    - 模式 3: RenderToSurface (显式离屏 RenderTarget，与屏幕历史快照解耦)    |
+--------------------------------------+--------------------------------------+
                                       | 逐脏区/条带调度 + 严格遮挡剔除
                                       v
+-----------------------------------------------------------------------------+
|  Modular Raster & Codec Engine (CMake / Kconfig / PIO 真正排除未启用源码)   |
|  +-----------------+ +-----------------+ +---------------+ +--------------+ |
|  | Core Fast 2D    | | Vector Coverage | | Runtime TTF   | | Image Codecs | |
|  | (RGB565 快路径  | | (有界扫描线直出 | | [stb_truetype]| | [QOI/PNGdec/ | |
|  |  + 预乘 ARGB8888| |  覆盖度给 L1    | | 两阶段收集 +  | |  JPEGDEC]    | |
|  |  + Alpha8)      | |  着色, 纯MIT/   | | 帧内 Pin LRU  | | 顺序直绘/    | |
|  |                 | |  Zlib 白名单)   | |               | | 离屏解码     | |
|  +-----------------+ +-----------------+ +---------------+ +--------------+ |
|  +------------------------------------------------------------------------+ |
|  | Post-Process & Filter Kit (显式局部离屏背景 + CustomPixelPass + Blur)  | |
|  +------------------------------------------------------------------------+ |
+--------------------------------------+--------------------------------------+
                                       | BeginFrame / WaitSurfaceReady / Present / EndFrame
                                       v
+-----------------------------------------------------------------------------+
|  IDisplayBackend (M5GfxBackend / Headless / WASM / 自定义 QSPI+TE 后端)     |
+-----------------------------------------------------------------------------+
```

---

## 3. 核心契约与六大能力模块设计

### 3.1 `Surface` 多格式契约、预乘 Alpha 与量化抖动

现有 `Surface` 仅绑定 `uint16_t*` 且隐含不透明语义。v2 将其升级为支持字节步长的多格式非拥有视图（保留旧 RGB565 构造与调用兼容，同时明确可写目标 `Surface` 与只读源 `SurfaceView`、缓冲重叠按字节区间校验、读写别名禁止）：

| `PixelFormat` | 字节/像素 | 语义与职责边界 |
| :--- | :---: | :--- |
| `kRgb565` / `kRgb565Swapped` | 2 B | **默认 UI 直出快路径**。目标视为不透明，100% 保持现有不透明填充、`Blit`、`SrcOver` 的逐字节结果；可选低成本饱和 `Add` |
| `kArgb8888` | 4 B | **预乘 Alpha（Premultiplied Alpha）离屏合成面**。透明清底；`DstIn`、`SrcIn`、透明 `Src` 清除、带透明边缘的双线性采样与高精度多层粒子组均在此执行 |
| `kAlpha8` | 1 B | **单通道覆盖度/蒙版画布**。用于构造完整范围的矢量/圆角蒙版（蒙版外覆盖度为 0，供 `DstIn` 裁切圆角照片）、TTF 字形缓存与单通道阴影 |

* **一次性量化与绝对坐标抖动**：高精度 `kArgb8888` 合成组在最终落回 `kRgb565`/`kRgb565Swapped` 时仅量化一次；支持可选有序抖动（以设备绝对 `(x, y)` 坐标锚定防条带/脏区跳变，量化后再做 565 字节交换；旧 RGB565 直出路径默认关闭抖动）。
* **离屏渲染入口（`RenderToSurface`）**：独立于屏幕历史快照，直接复用同一回放器渲染到调用方提供的离屏 `Surface`（SRAM 或 PSRAM）；离屏渲染成功后由调用方递增资源 `content_version` 发布新版本。

### 3.2 `DrawCmd` 扩展、资源版本化与 `DirtyTracker` 语义

保留**单条固定容量 `DisplayList`**、既有命令 `id` 与绘制顺序，不引入第二套命令流，并冻结三条 Diff 铁律：
1. **资源身份 + 内容版本（`content_version`）**：`id` 标识场景绘制项，**`(resource_id, content_version)`** 标识本帧读取的可变内容（形变 `Path`、渐变 stops、离屏 `Surface`、蒙版、后处理参数）。外部原地形变或更新离屏画布后递增 `content_version`，彻底杜绝“同地址改内容被判静止帧”的动画冻结问题。`content_hash` 仅作可选预计算加速，碰撞与版本回绕均走保守失效。
2. **帧内描述符 Arena 与独立语义快照**：基础图元继续内联在 `DrawCmd` 中，避免 L3 双份命令数组膨胀；6-float 矩阵、渐变色标、路径视图等放入调用方提供的帧内描述符 Arena（至少存活至本帧光栅结束）。历史比较仅读上一帧保存的轻量语义快照（版本、有效绘制状态、设备空间覆盖矩形），绝不解引用上一帧 Arena、缓存槽或 `user_data`。
3. **严格遮挡剔除与显式执行状态**：
   * 变换、采样模式、混合模式、裁剪或 `content_version` 变化均触发 Diff，重绘旧/新设备空间完整覆盖范围（含描边、AA 与采样足迹）。
   * 遮挡剔除仅在**整个所需区域内输出完全不依赖下层像素**时成立（旋转图像包围盒、半透明、非 `kSrc`/`kSrcOver` 混合、空间滤镜绝不误判为完全遮挡）。
   * `Compositor::RenderFrame` 返回显式 `RenderStatus`（`kOk`、`kIdle`、`kInvalidConfig`、`kScratchExhausted`），彻底区分“真正静止”与“配置非法/容量不足”；`FrameStats` 区分提交像素、实际重放像素、scratch 高水位与 DMA 等待统计。

### 3.3 2D 仿射变换栈与统一作用域隔离

* **`Matrix2D`**：6-float 2×3 仿射矩阵 `[a, b, c, d, tx, ty]`，显式定义列向量右乘顺序与设备空间裁剪语义；奇异矩阵（不可逆或溢出）安全拒绝，不产生未定义行为。
* **统一作用域状态锁（扩展 `ClipGuard` → `StateGuard`）**：将 `clip`、`z_layer`、`transform`、`quality_hint` 与蒙版纳入同一作用域深度锁，`CustomCanvas` / `CustomInteractive` / `ScrollView` 退出时 100% 精确恢复所有 Canvas 状态，杜绝状态泄漏到相邻控件。
* **快路径守恒**：单位矩阵或纯整数平移 100% 走现有轴对齐零开销路径；旋转/缩放走仿射 `BlitTransform` / `AlphaMaskTransform`（支持 `SampleMode::kNearest` / `kBilinear`，显式 `SampleMode` 优先级高于 `QualityHint`）。

### 3.4 有界矢量路径引擎与通用着色（模块化：`MCUI_RENDER_VECTOR`）

* **关键架构裁决（直出覆盖度，零 565↔ARGB 往返搬运）**：
  * **暂缓引入原版 PlutoVG**：经源码级审计，PlutoVG v1.3.3 编入的 `plutovg-ft-raster.c` / `plutovg-ft-stroker.c` 采用 **FTL（FreeType Project License）**，超出本项目 MIT/Apache-2.0/BSD/Zlib 白名单，且其原生 ARGB32 输出在 RGB565 条带下会带来 `6–12 B/px` 桥接带宽开销与内部 `realloc`。
  * **首选架构**：采用**严格白名单（MIT / Zlib）的有界抗锯齿扫描线光栅器**（优先验证自研极简 MIT 扫描线或剥离 `realloc` 后的 Zlib [NanoSVG](https://github.com/memononen/nanosvg) 光栅核，在无 PSRAM 板上实测峰值 SRAM、Flash 增量与帧时后定型），**直接输出行覆盖度（coverage spans）交由 L1 着色器一次性写入 RGB565 / 预乘 ARGB8888 / Alpha8**。
* **核心原语**：
  * `PathVerb`（`MoveTo` / `LineTo` / `QuadTo` / `CubicTo` / `Close`）、只读 `PathView` 与基于固定 Arena 的 `PathBuilder`（支持静态常量路径、帧内复制与原地形变）。
  * `FillPath`（`kNonZero` / `kEvenOdd`）与 `StrokePath`（线宽、Cap、Join、Miter）；曲线展开、边表与 span 均设固定 scratch 上限，容量不足在首个 `Present` 前返回 `RenderStatus::kScratchExhausted`。
  * `Paint`：`kSolid`、`kLinearGradient`、`kRadialGradient`（2–8 色标固定表 + `SpreadMode`）、`kPattern`（`SurfaceView` + 局部矩阵 + `TileMode`）。
  * `BlendMode`：`kSrcOver`、`kSrc`、`kAdd`（明确编码通道饱和规则）、`kMultiply`、`kScreen`、`kDstIn`、`kSrcIn`。

### 3.5 可编程像素后处理与真毛玻璃契约（模块化：`MCUI_RENDER_EFFECTS`）

* **首版真毛玻璃落地策略**：优先采用**显式局部离屏背景**（将卡片后方背景渲染/拷贝至调用方固定离屏 `Surface` → 原地降采样 `FilterStackBlur` → `BlitTransform` 双线性铺回 + 半透明底色 + 1px 高光边 + 可选确定性 `FilterNoiseOverlay`）。预算完整计入卡片外邻域、中间行缓冲与输出尺寸，零条带接缝、帧率完全可控。
* **`CustomPixelPass` 与二维扩边契约（作为后续执行优化）**：
  * 回调接收带绝对原点的**只读输入快照**、限定写入的**输出中心区**及**固定 scratch**（逐像素算子可声明原地安全；空间滤镜禁止从整帧 framebuffer 读取可能已被上层或前块污染的像素，输入必须严格为本帧该命令之前的背景）。
  * **双向脏区传播**：反向从待提交区推导需重放的下层二维邻域（同时覆盖 x 与 y 轴切块）；正向将背景变化通过滤镜半径传播至滤镜输出与上层。
  * **容量与 DMA 所有权守恒**：对称半径 `R`、工作面高 `H` 时可用中心高度为 `floor((H - 2R) / align_y) * align_y`（宽同理）；工作区算不下时在 `BeginFrame` 前返回 `kScratchExhausted` 及所需空间。DMA 提交阶段**仅将中心区紧密打包到空闲 DMA 条带**，严格按底层缓冲首地址等待复用，绝不提交带 halo 的子视图破坏 `M5GfxBackend` 单次 `pushImageDMA` 快路径与等待判定。

### 3.6 运行时 TTF 字体与编码图片解码（模块化：`MCUI_RENDER_TTF` / `MCUI_RENDER_CODECS`）

* **运行时 TTF（[stb_truetype](https://github.com/nothings/stb/blob/master/stb_truetype.h)，MIT / Public Domain）**：
  * **两阶段收集 + 帧内 Pin 模型**：录制阶段记录 `(font_id, font_version, glyph_index, size_px, raster_flags)` 键与位置；提交前统一收集去重本帧所需字形并填充到调用方固定 Atlas 缓存，**Pin 锁定至本帧最后一次 CPU 光栅读取完成**；LRU 仅在未 Pin 槽间淘汰。同一字形重装到不同槽号不触发视觉 Diff。
  * **容量耗尽明确契约**：若单帧唯一字形数超过 Atlas 槽容量，在 `BeginFrame` 前返回 `kScratchExhausted`（可选提供调用方显式配置的位图降级后备），绝不驱逐已 Pin 槽或画到半页才失败。
  * `stb_truetype` 内部 `STBTT_malloc` 接管至独立有界 scratch；位图光栅轨道独立于 `MCUI_RENDER_VECTOR` 开启，**字形轮廓转 `Path` 才依赖 `MCUI_RENDER_VECTOR`**。
* **编码图片解码（按格式独立裁剪）**：
  * **[QOI](https://github.com/phoboslab/qoi)**（MIT，改造为写入调用方预分配目标 `Surface`，不调用隐式 `malloc`）、**[PNGdec](https://github.com/bitbank2/PNGdec)**（Apache-2.0，固定低 RAM 逐行解码，注明不支持隔行 PNG）、**[JPEGDEC](https://github.com/bitbank2/JPEGDEC)**（Apache-2.0，支持 1/2/4/8 缩放与 ESP32-S3/P4 SIMD，注明渐进 JPEG 为 DC 缩略解码）。
  * **消费语义明确区分**：流式逐行/逐块直绘限定为可顺序消费的一次性操作（如静态启动图/单次整帧铺底）；需要旋转、缩放、平移或配合脏区/滤镜反复回放的图片，统一解码至带 `content_version` 的离屏 `Surface`（或有界图块缓存）。

---

## 4. 模块化按需裁剪与验收口径

三套构建系统（**CMake**、**ESP-IDF `Kconfig`**、**PlatformIO `build_flags` + `srcFilter`**）均须按开关**真正排除未启用模块的源文件**，并通过最终固件链接 map 文件核验 Flash、静态 RAM、DMA 内存、最大连续空闲块与零未授权第三方符号。

| 功能开关 | 依赖 | 启用内容 | 关闭验收口径 |
| :--- | :---: | :--- | :--- |
| *(Core Base)* | — | 多格式 `Surface`、资源版本、`RenderStatus`、`RenderToSurface`、`Matrix2D`、仿射 `Blit/Mask`、`Src/SrcOver`、一次性量化 | 必选基线，旧 L2/L3 源码兼容、565 像素一致 |
| `MCUI_RENDER_VECTOR` | Core | 有界抗锯齿扫描线、`PathBuilder/View`、`FillPath/StrokePath`、渐变与 Alpha8 覆盖度 | 固件 map 无矢量模块符号，0 B 增量 |
| `MCUI_RENDER_EFFECTS` | Core | 局部离屏滤镜工具库（`StackBlur`/`ColorMatrix`/`Noise`）、`CustomPixelPass`、二维扩边与 `Add`/混合扩展 | 固件 map 无滤镜符号，0 B 增量 |
| `MCUI_RENDER_TTF` | Core（轮廓转 Path 可选依赖 `VECTOR`） | `stb_truetype` 适配、两阶段收集 + 帧内 Pin LRU Glyph Cache | 固件 map 无 TTF 符号，0 B 增量 |
| `MCUI_RENDER_CODEC_QOI` / `PNG` / `JPEG` | Core | QOI / PNGdec / JPEGDEC 解码至 `Surface` 及顺序流式直绘 | 逐项验证关闭后 0 链接符号 |

### 4.1 性能与内存度量纪律
* **内存池分账**：所有可选扩展模块的运行内存严格分为三类——初始化资源池、持久缓存（如 Glyph Atlas / 离屏图，可置 PSRAM）、以及可复位的固定帧级 `scratch`（每帧结束归零复位，热路径零 `malloc`/`realloc`）。
* **大规模动态负载基准**：针对粒子/高密度图元场景实测 `DisplayList::Push` 查重与 `DirtyTracker` 顺序检测开销；若录制成为瓶颈，为 `DisplayList` 增加调用方传入的固定哈希索引表将录制压回 O(1)。板端基准统一在真实异步双条带配置下实测冷帧、稳态 P95 与无 PSRAM 场景。

---

## 5. 分阶段落地路线图（Spec 13–16）

| Spec | 交付范围 | 核心放行条件 |
| :--- | :--- | :--- |
| **Spec 13：基础契约、多格式 Surface 与离屏渲染** | 冻结多格式 `Surface`/`SurfaceView`（字节步长、预乘 `ARGB8888`、`Alpha8`）、`content_version`、历史语义快照、`RenderStatus`、统一 `StateGuard`、`RenderToSurface`、`Matrix2D` 变换栈、仿射 `BlitTransform`/`AlphaMaskTransform`、`Src`/`SrcOver` 与一次性绝对坐标抖动量化；同步接入 CMake/IDF/PIO 模块化开关。 | 旧 L2/L3 源码 100% 兼容；默认 RGB565 逐字节一致；同地址改内容递增版本立即触发刷新；透明边缘、Swapped 与非紧密步长全绿。 |
| **Spec 14：有界矢量路径、着色与蒙版** | 先完成纯 MIT/Zlib 有界扫描线在无 PSRAM 板上的 SRAM/Flash/帧时原型对比，再交付 `PathBuilder`/`PathView`、`FillPath`（NonZero/EvenOdd）、`StrokePath`、线性/径向渐变与 `Alpha8` 覆盖度蒙版；**以纯矢量多角色卡通 Splash Screen（预烘焙 Logo 路径，零依赖 Spec 16）作为 Headless 验收**。 | 覆盖孔洞、自交、尖角、原地形变与 scratch 耗尽报错；记录最坏 scratch 峰值、Flash 增量与无 PSRAM 板帧时。 |
| **Spec 15：高阶混合、后处理与真毛玻璃** | 交付 `BlendMode` 扩展（`Add`/`Multiply`/`Screen`/`DstIn`/`SrcIn`）、显式局部离屏背景真毛玻璃、确定性噪声与内置 `StackBlur`/`ColorMatrix`；随后接入 `CustomPixelPass` 与二维扩边/双向脏区传播。 | 同质量设置下整幅参考与条带模式逐像素一致；卡片外背景变化正确传入卡片内；变更条带尺寸与脏区顺序零接缝；以真毛玻璃卡片 + 加法发光粒子验收。 |
| **Spec 16：运行时 TTF 与编码图片解码** | 字体与 Codec 独立验收：`stb_truetype` 两阶段收集 + 帧内 Pin LRU Glyph Cache（位图轨道仅依赖 13，轮廓转 Path 依赖 14）；QOI / PNGdec / JPEGDEC 解码至 `Surface` 及顺序直绘（仅依赖 13）。 | 强制触发 Atlas 满、字形重装、超大字形、不可回退数据流与不支持格式；逐项验证关闭各开关后的链接 map 零符号残留。 |
