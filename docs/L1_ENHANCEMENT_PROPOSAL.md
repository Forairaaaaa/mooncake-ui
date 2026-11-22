# mooncake-ui L1 能力查漏与增强架构蓝图（v1.x 定稿蓝图 Rev 4）

* **文档状态**：`Approved Blueprint (Rev 4)`（已吸收 Astra 两轮跨模型架构评审全部技术与战略裁决，并经 Owner 拍板确认）
* **目标模块**：`mcui::render`（L1 渲染引擎层）
* **关联基线**：`docs/ARCHITECTURE.md`（v1.0 已验收基线，commit `68749a0`）、`docs/L1_ARCHITECTURE.md`（Rev 2）、`AGENTS.md`（已同步分层内存与克制注释规范）

---

## 1. 战略裁决与总体方向（v1.x）

围绕第一性目标——**在现代彩色 MCU（ESP32/S3/P4/RP2350/STM32H7）上构建真正好用、AI 友好、性能扎实的 2D 渲染引擎**——本蓝图冻结以下五项全局战略原则：

1. **坚持热路径零隐式堆，松绑初始化与托管便利层**：每帧录制、`PrepareFrame`、逐条带回放与 GIF 播放零隐式堆分配（用 `CountingAllocator` 验证帧内 0 分配）；初始化、资产加载与帧前预算预留允许显式注入 `IAllocator`（区分 `kDefault`/`kPsramPreferred`/`kPsramRequired`/`kDmaSram`，默认堆实现独立提供以保证核心静态库零堆符号）。
2. **重构默认 ID 与版本用法，保留底层显式入口**：L1 提供作用域稳定整数哈希 ID 生成器（不向上依赖 L2 `WidgetId`）与托管资源自动递增版本号（仅在成功修改/发布后递增，保留裸指针 `MarkDirty()`）；`DisplayList` 明确区分重复 ID 与容量耗尽。
3. **克制不变量注释**：`AGENTS.md` 已同步放宽为“严禁废话注释、TODO 与废代码；允许在非显而易见的数学约定、借用期限与硬件同步点旁写 1–2 句可验证不变量说明”。
4. **独立裁剪 + 分层验证**：继续保持 7 个模块开关物理排除源文件与零符号残留；日常 PR 验证全关 + 7 单开 + 全开 + 真实交互组合（`VECTOR+TTF`、`VECTOR+EFFECTS`），发版或修改公共布局/构建脚本时执行 128 组合轻量编译/链接/禁用符号检查。
5. **硬件 2D / SIMD 暂缓新增公共异步接口**：现有 `IRasterizer` 已支持同步 SIMD 或条件分派；待在真实 S3/P4/H7 板端测出像素一致且端到端更快的算子后，再决定是否抽异步同步接口。

---

## 2. 四期落地路线图（Spec 17–20）

| Spec | 交付范围 | 核心设计不变量（吸收两轮全部 P0/P1） |
| :--- | :--- | :--- |
| **Spec 17：分层内存便利层、L1 稳定 ID 与原子九宫格** | `IAllocator`（对齐 + 内存域，默认堆独立于核心库）、单块有界 `FrameArena`（平凡析构、Checkpoint/Rollback、由调用方持有并在最后一次消费者回放后显式 `Reset`）、`OwnedSurface`（失败保旧、成功自增版本）、`DrawIdGen`/`DrawIdScopeGuard`、`Compositor` 帧前历史表容量校验、`BlitSubSurface` 与原子 `BlitNineSlice`（`EdgeMode::kClamp` 格内夹紧防双线性接缝 + 缩小比例折算） | `libmcui_render.a` 维持 0 堆符号；`CountingAllocator` 验证帧内 0 分配与第 N 次失败 0 泄漏；`Compositor` 历史表溢出在 `BeginFrame`/`Present` 前返回 `kScratchExhausted`；九宫格半透明双线性渲染与独立全帧参考图逐字节一致；用现有 `l1_media_showcase` 验证样板代码缩减 |
| **Spec 18：顺序 `ReadStream` 与 GIF 动图解码（`MCUI_RENDER_CODEC_GIF`）** | `ReadStream`（有界预读缓冲、短读累计、真正支持 `seek == nullptr` 单遍顺序流，明确 EOF/取消/I/O 错误语义）、`AnimatedGIF`（锁定 SHA `17a6a2e`，Apache-2.0，RAW 行回调 + 自有 L1 合成器，严禁 `GIFPlayer.h` 与帧内 `malloc`）、四段式内存查询 + 严格 Disposal 3（无备份改写前报 `kUnsupportedFormat`、不足报 `kScratchExhausted`、中途截断回滚或标失效防半帧）、`PNG`/`JPEG` 顺序流重载、托管 `GifPlayer`（显式备份预算、非 seek 流重播报 `kInvalidConfig`） | 首版 GIF 走完整旧/新 `bounds` 刷新；7 开关纳入 `codecs.h`/CMake/Kconfig/`library.json`（修正 PIO 裁剪）；覆盖局部/全局调色板、透明跳写、交错行、Disposal 0/1/2/3、宽整数 `delay_ms`（保留 0 延时）与独立全帧参考图校验 |
| **Spec 19：矢量表达力增强与扫掠渐变（`MCUI_RENDER_VECTOR`）** | 原子化 `PathBuilder::AddSvgPath`（显式长度、失败回滚、仅容量耗尽置 `Overflowed()`、完整 SVG 1.1 含 `A/a` 4 组合与 `<=90°` 三次曲线整体校验）+ `OwnedPath`（扩容构建新存储成功后整体替换）、外置 `StrokePattern`（`Dash` + `TrimPath` + 独立切分次数上限与前向检查、`PrepareFrame` 与 `Draw` 共用切分器、跨零/闭合接缝/非均匀变换冻结）、`ConicGradient`（弧度顺时针、分支切线、中心点、零扫角、整圈 `2π`、Bayer 抖动） | 实测并验证 Spec 19 落地后 `sizeof(DrawCmd)`；验证恰好够/少 1 B `VectorScratch` 边界零 `BeginFrame`/`Present`；跨条带虚线独立全帧参考一致；无 PSRAM ESP32 实测 `atan2f` 帧时 |
| **Spec 20：通用 `Alpha8` 蒙版、多行排版与离屏投影** | 修订版方案 A 通用 `Alpha8` 蒙版下沉 Core（描述符归属调用方/`FrameArena`、移除 `vector_path` 重复字段、实测 64 位与 `wasm32` `sizeof(DrawCmd)`、关闭 `Covers()` 与 RGB565 直拷快路径、明确 `Clear` 与 `Src`/`SrcOver`/`DstIn`/`SrcIn` 在界外/0 覆盖/部分覆盖语义）、多行排版 `TextLayout`（对齐/折行/`max_lines`/省略号 + 显式长度 `TextTtfN` + 位图码点分段 + 最终省略号进 `PrepareTtfText` Pin）、显式离屏零扩边 `FilterDropShadow`（负偏移/容量查询/不重叠） | 移动蒙版（`VECTOR=OFF` 贴图 + 独立 `TTF=ON`）、正文满 Atlas 补 `.` 溢出用例、负偏移阴影与独立全帧参考图逐字节校验；描述符换地址内容不变仍返回 `kIdle`（修正 `EqualPaint` 指针比较假阳性） |

---

## 3. 统一验收红线

1. **底层核心静态库零隐式堆**：`libmcui_render.a`、`libmcui_core.a`、`libmcui_kit.a` 始终不包含未定义 `malloc`/`calloc`/`realloc`/`free`/`operator new`；帧内热路径通过 `CountingAllocator` 验证分配次数严格为 `0`。
2. **独立全帧参考图校验**：所有局部刷新场景同时比对**独立整帧全量重绘参考图**、局部直写与多组条带尺寸/脏区顺序。
3. **跨平台构建与体积透明**：Headless（OFF / 单开 / 交互组合 / ALL ON）、ASan/UBSan、WASM 与 ESP-IDF 5.4 ESP32 无 PSRAM 全绿，记录 Flash、静态 RAM、scratch 高水位与最大连续可用块。
