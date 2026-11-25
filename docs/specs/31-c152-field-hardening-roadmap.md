# Spec 31：C152 实战反馈总纲与切片演进规划（Field Hardening Roadmap）

- **Spec 编号**：Spec 31（总纲，后续按切片独立冻结为 `Ready` 子 Spec）
- **状态**：`Draft`（**禁止编码开工**；已完成 Architect 与 `codex 6.2 astra` 双盲横向对比收敛，待 Owner 拍板切片顺序后逐片冻结为 `Ready`）
- **所属 Phase**：v1.8 Field Hardening & Agent Skill Crystallization
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`
- **依赖基线**：v1.7（`a108fb1`，已验收归档 Spec 01–30）
- **反馈来源**：`c152-stopwatch-userdemo`（`6f463d8`，基于 `c9b8e85` / Spec 25 的实机迁移日志、基准测试与候选补丁）

---

## 1. 背景、版本代差核销与分诊原则

本总纲吸收 `c152-stopwatch-userdemo`（ESP32-S3 240 MHz + 466×466 CO5300 QSPI 圆屏）全量迁移 LVGL 至 `mooncake-ui` 的实战反馈，并经双盲横向审计交叉核实，严格区分以下三类事项：

### 1.1 版本代差与既有能力核销（无需重复建设）
* **滚轮与高频数字翻滚**：主干 `312bef3`（Spec 30）已提供 L3 `Roller`（有界/循环、惯性吸附、外部绑定）与 `NumberFlow`（按位权稳定子 ID）。
* **超 24B 位图文字居中折行**：L1 `LayoutBitmapText` / `DrawBitmapTextLayout` 在 `c9b8e85` 已有并在 `e8d20e9`（Spec 26）接入 L3 `Label`；单条 `Canvas::Text` 24B 内联上限属设计边界不变。
* **模态层与确认框骨架**：`937fb98` / `587ce3b` / `b2ee29e`（Spec 27–29）已提供 `LayerStack`、焦点恢复链、`min_z_layer` 与按压清理；跨多个独立 `Compositor` 交接仍须宿主显式调用 `InvalidateAll()`。
* **图片控件与九宫格卡片皮肤**：`e8d20e9`（Spec 26）已提供 L3 `Image` 与 `NineSlice` 卡片皮肤。
* **圆弧扫描行与三段帧时拆分**：`spec25-arc-scanline.patch` 已在 `c9b8e85` 入库，`examples/esp_idf_m5unified` 已拆报渲染、提交等待与帧尾耗时。

---

## 2. 切片路线图与明确拒绝项（Scope, Slices & Non-Goals）

### 2.1 切片路线图（共 5 个低耦合独立切片）

| 切片 | 主题 | 所属层级 | 核心目标 | 优先级 |
| :--- | :--- | :--- | :--- | :--- |
| **Slice 31A** | **输入与交互正确性修复（双 Bug）** | L2 (`mcui::core`) + L3 (`mcui::kit`) | 1) 修复 `GestureRecognizer::Tick` 单槽达长按阈值时吞 `kLongPress` 的状态机 Bug，并补全 `Tick` / `ProcessPointer` 容量与截断契约；<br>2) **【横向审计新增】** 修复 `PageBuilder::Slider` 在 `ScrollView` 裁剪后误将裁剪 `hit_rect` 传给 `UpdateRange` 作为值域分母导致的数值失真 Bug | **P0（正确性修复）** |
| **Slice 31B** | **L1 无损光栅化热路径提速** | L1 (`mcui::render`) | 1) 不透明无描边 `DrawRoundRect` 行内保守实心跨度快路径（优先锁定已实证的 RGB565/Swapped `Legacy` 保真分支，附 `±0.55f` 覆盖率数学证明）；<br>2) `MCUI_RENDER_VECTOR` `FillPath` 双反向交点子扫描线等价积分快路径 | **P0（高 ROI 普适性能）** |
| **Slice 31C** | **VectorScratch 可见宽度对齐 & Canvas 变换契约** | L1 (`mcui::render`) + `docs/` | 1) **【双盲交叉发现】** 将 `MeasureVectorScratch` 的 `coverage` 预检宽度由 `viewport.width` 收窄至 `visible.width`，并**同步在 `DrawVector` 入口将 `cmd.bounds` 交入 `visible`**，确保预检宽度是回放宽度的严格上界，消除“预检通过但回放爆 scratch”的静默风险；<br>2) 固化 `Canvas::PushTransform` 作用范围契约与测试 | **P1（容量正确性与契约）** |
| **Slice 31D** | **流式图片轻量头部探测** | L1 (`mcui::render`) | 保留现有严格 `ProbePng` / `ProbeJpeg`（全流校验语义不变），新增语义明确的轻量读头接口（PNG 与 JPEG 分离受各自编译开关控制），无需预知宽度即可获取尺寸、格式与 scratch 预算 | **P1（API 易用性）** |
| **Slice 31E** | **经验沉淀与低优可选扩展** | `docs/` + Skill（可选 `font`） | 1) 将双盲提炼的 7 条反模式与最佳实践正式沉淀进 `docs/AI_REFERENCE_BACKLOG.md` 及 `$MooncakeUI` Skill；<br>2) 仅在出现第二个通用复用场景时再评估 `BitmapFont` 可选稀疏字偶距表（默认 `nullptr` 零开销） | **P2（Skill 与按需扩展）** |

### 2.2 明确非目标与拒绝项（Explicit Rejections & Non-Goals）

1. **拒绝按原案合入 `roundrect-fast-quality.patch`（`QualityHint::kFast` 拖动锯齿化）**：
   - 需扩张公开 `DrawCmd::round_rect` 载荷、修改 `DrawCmdContentEquals`（甚至在描边/半透明不可用快路径时触发无效重绘），并迫使业务侧维护“拖动/惯性/回弹硬边 → 停稳恢复 AA”状态机；
   - 保留 AA 的实心圆角快路径已将 C152 设置页拖动整帧压至 **33.78 ms**（合成 13.27 ms），硬边仅 **32.74 ms**（合成 12.17 ms），缺少同镜像证据证明牺牲画质有足够增益。
2. **拒绝将 `roundrect-straight-span.patch` 与实心圆角补丁并存**：两套实现改同一行循环且直段法对正圆盘（`w == 2r`）失效；统一采用覆盖圆盘的保守行内实心跨度方案。
3. **拒绝将 C152 板级显示驱动移入库本体**：GPIO38 TE、扫描线 380、面板偏移与 CS/DMA 事务属于宿主后端；库侧仅提供后端契约示例与回归测试。
4. **拒绝将单项目视觉或历史格式固化进默认行为**：不引入 Adam7 / 16-bit PNG、不为 `AlphaMaskTransform` 平移末位 ±1 改双精度、不把外扩拇指与 10 px 拖动/松手提交策略硬塞进 L3 `Slider` 基础契约。

---

## 3. 预计目录与文件清单（按切片映射）

> 精确文件列表以各切片冻结为 `Ready` 的子 Spec 为准。

* **Slice 31A（输入与交互正确性）**
  * `include/mooncake_ui/core/gesture.h`、`src/core/gesture.cc`、`tests/unit/test_input_gesture.cc`
  * `include/mooncake_ui/core/behaviors.h`（若分离 `hit_rect` 与 `track_rect`）或 `src/kit/builder.cc`、`src/core/behaviors.cc`、`tests/unit/test_kit.cc`
* **Slice 31B（L1 无损光栅热路径）**
  * `src/render/software_rasterizer.cc`、`src/render/vector_rasterizer.cc`
  * `tests/unit/test_raster_quality.cc`、`tests/unit/test_vector.cc`
* **Slice 31C（VectorScratch 可见宽度对齐 & 变换契约）**
  * `src/render/software_rasterizer.cc`（`DrawVector` 交入 `cmd.bounds`）、`src/render/vector_rasterizer.cc`（`MeasureVectorScratch` 改传 `visible.width`）
  * `tests/unit/test_vector.cc`、`tests/unit/test_raster_quality.cc`（或 `test_ergonomics.cc`）
  * `docs/L1_ARCHITECTURE.md`
* **Slice 31D（流式图片轻量读头）**
  * `include/mooncake_ui/render/codecs.h`、`src/render/codec_png.cc`、`src/render/codec_jpeg.cc`
  * `tests/unit/test_codecs.cc`
* **Slice 31E（Skill 沉淀与可选扩展）**
  * `docs/AI_REFERENCE_BACKLOG.md`（及后续 Skill 文档）

---

## 4. 各切片关键技术设计要点

### 4.1 Slice 31A：输入与交互双 Bug 修复
1. **`GestureRecognizer::Tick` 单槽长按**：
   - `max_out == 0 || out_events == nullptr`：保持现有测试契约（消费状态、返回 `0`）；
   - `max_out == 1` 且达长按阈值：优先输出 `kLongPress`（`progress == 1.0f`），返回 `1`；
   - `max_out >= 2` 且达长按阈值：保持 `kLongPressProgress` 在前、`kLongPress` 在后，返回 `2`。
   - 文档/Spec 明确说明：`ProcessPointer` 单次最多可产生 2 个事件（如 `kDragStart` + `kDragMove`、`kDragEnd` + `kSwipe`/`kEdgeSwipe`），调用方仍应为 `ProcessPointer` 提供至少 2 个槽位。
2. **`PageBuilder::Slider` 裁剪值域失真修复**：
   - 根因：`PrepareInteraction` 将 `hit_rect` 与 `scroll_->visible_clip` 求交，而 `Slider` 将该裁剪框直接传入 `core::UpdateRange` 作为归一化分母，导致同一触点在控件半遮挡时数值跳变（例如 100 px 轨道被裁到 50 px 时，点 `x=49` 从 `49.49` 跳到 `100.0`）。
   - 修复：区分**可见命中区**（决定能否起拖/点击命中）与**完整逻辑轨道区**（用于归一化值域计算），与 `SegmentedControl` 保持一致；捕获拖动后仍可沿完整轨道拖至两端，键盘与旋钮步进不受影响。

### 4.2 Slice 31B：L1 无损光栅热路径
1. **不透明无描边 `DrawRoundRect` 行内实心跨度**：
   - 先限定已实证收益且零风险的 `Legacy`（RGB565 / RGB565Swapped、`kSrcOver`、无 `alpha_mask`、无抖动、`color.a == 255`、`border == 0`）分支；
   - 正式冻结 Spec 时给出保守裕量（如 `±0.55f`）与 `Coverage(distance)` 阈值（`distance ∈ (-0.5f, +0.5f)`）及最大 `int16_t` 坐标下的精度论证；
   - 验收覆盖两字节序、奇偶尺寸、正圆盘（`r == min(w, h) / 2`）、极小半径（`0/1/2`）、负原点、圆屏 `IMaskSpanProvider` 与窄条带裁剪，与原逐像素 SDF **bit-exact 一致**。
2. **矢量 `FillPath` 双反向交点快速积分**：
   - 仅当 `left >= 0 && count == 2 && crossings[0].direction != crossings[1].direction` 时触发，跳过排序与 winding 循环，直接对 `[min(x0, x1), max(x0, x1)]` 积分；
   - 验收覆盖 `kNonZero` 与 `kEvenOdd`、交点重合、整数右端点、负裁剪、多轮廓及自交回退路径，逐像素一致，且 `MCUI_RENDER_VECTOR=OFF` 零符号残留。

### 4.3 Slice 31C：`VectorScratch` 可见宽度预检对齐 & `Canvas::PushTransform` 契约
1. **预检与回放可见区严格对齐**：
   - `SoftwareRasterizer::MeasureVectorScratch` 中 `visible = viewport.Intersect(cmd.clip).Intersect(cmd.bounds)`，改传 `visible.width` 给 `work.Build(cmd, visible.width)`；
   - **关键不变量**：`SoftwareRasterizer::DrawVector` 中同步将 `cmd.bounds` 交入 `visible`（`clip.Intersect(cmd.clip).Intersect(cmd.bounds).Intersect(target_rect)`），保证回放时的 `clip.width <= preflight_visible.width` 恒成立，杜绝预检通过但回放期 `coverage` 分配失败的静默丢绘制隐患。
2. **`Canvas::PushTransform` 契约固化**：
   - 明确覆盖矩阵：Surface 系列（`BlitSurface`/`BlitSubSurface`/`BlitTransform`/`BlitNineSlice`）、变换 Alpha8、矢量路径与 `CustomPixelPass` 边界受变换栈影响；基础几何（`FillRect`/`RoundRect`/`Line`/`Arc`）、文字、整数 `Blit`/`AlphaMask` 与 `clip` 维持屏幕坐标。

### 4.4 Slice 31D：流式图片轻量头部探测
* 保留现有 `ProbePng` / `ProbeJpeg` 的全流校验语义，新增语义清晰的轻量读头 API（如 `ProbePngHeader` / `ProbeJpegHeader`，固定极小栈开销、无需按未知宽度预先分配 `CodecScratch`）：
  * PNG：校验签名与 `IHDR` 及其 CRC（必要时读取至 `PLTE`/`tRNS` 或首个 `IDAT` 前以确定 `native_format` 与 `channels`）；
  * JPEG：顺序扫描至 `SOF0`/`SOF2`（尊重 `JpegScale` 与尺寸上限），不进入熵解码；
  * 明确文档契约：`ReadStream` 读头会消费流前缀且不保证可 `seek`，区分“头部合法”与“整图可解”；PNG 与 JPEG 受各自编译开关独立控制。

### 4.5 Slice 31E：`$MooncakeUI` Skill 反模式与最佳实践沉淀（双盲收敛 7 条铁律）
1. **先核实真实显示路径，再解释 FPS**：`kPartialStrip` 本身不等于双缓冲或 DMA 直送；必须标清是否关闭面板 PSRAM FB、`use_dma` 配置及最后同步点，拆报 `render_us` / `present_wait_us` / `end_frame_us`。
2. **先同策略测后端，再测换层收益**：设置页同策略 L3→L1 仅省 0.65 ms（46.69→46.04 ms），而换双 SRAM DMA 直送从 34.50 ms 降至 15.88 ms（P95 16.77 ms、提交间隔 17.11/17.77 ms，仍须结合留尾与目视撕裂验收，不可草率宣称稳定 60 FPS）。
3. **SPI/QSPI 三端字节序一致 + 区分内存域**：面板总线、渲染目标、不透明静态素材统一 `kRgb565Swapped`；直接写慢速 PSRAM 会把合成耗时翻倍（12.05→23.18 ms），抵消拷贝节省。
4. **离屏缓存只缓存“低频更新 + 高计算回放”，实测缓存粒度**：弧形旋转时钟缓存使合成 37.03→3.38 ms；整颗纯色按钮缓存进 PSRAM（90 KB）反而使拖动 45.98→52.23 ms。
5. **按独立变化单元分配稳定 ID，分开报告脏像素/条带数/送屏像素**：秒表按位拆 ID 将脏区 12,008→936 px；强合并单脏区反增绘制面积（151k→193k px）。
6. **后端排查完后，允许证据把热点指回 L1 或应用侧特化绘制**：FFT 后端仅占 6.33 ms，核心瓶颈在 40 条 8× 子扫描线路径回放与中央圆盘；库侧保真提速后若仍超预算，应在应用侧权衡特化绘制或视觉规格，而非污染通用矢量语义。
7. **显示交接与跨帧 DMA 生命周期显式验收**：多 `Compositor` 交接须 `InvalidateAll()` + 清理前台触摸；末条留尾 DMA 必须覆盖同槽复用、空闲轮询、下一帧与退出释放四条路径。

---

## 5. 边界条件、内存与合规约束

1. **三层单向依赖**：严禁破坏 `mcui::kit` → `mcui::core` → `mcui::render` → `HAL / Backend`。
2. **热路径零隐式堆分配**：`libmcui_render.a`、`libmcui_core.a` 零默认堆分配符号；禁用异常与 RTTI（`-fno-exceptions -fno-rtti`）。
3. **可选开关隔离**：7 个可选开关关闭时零符号残留。
4. **注释红线**：非 `examples/` 严格遵守 `AGENTS.md` §3.1 极简不变量注释规则。

---

## 6. 总验收标准框架

每个切片冻结为 `Ready` 并交付时，必须通过：
1. `cmake --preset headless` 在 ALL OFF / ALL ON / 目标开关组合下零警告编译通过；
2. `ctest --preset headless --output-on-failure` 100% 通过，并附带切片专项回归与差分用例；
3. 非 `examples/` 零废话注释检查、三层单向依赖检查、以及必要时的无头诊断校验。

---

## 7. 变更日志（Changelog）

* **2026-11-25（v2 Draft）**：吸纳 `codex 6.2 astra` 双盲横向审计结果并完成源码复核：
  1. 在 Slice 31A 新增主干实锤 Bug：**`PageBuilder::Slider` 滚动视口裁剪后取值失真修复**，并补充 `ProcessPointer` 多槽契约说明；
  2. 将 **`VectorScratch` 可见宽度预检对齐** 独立为 Slice 31C，并补充 Architect 源码核查发现的 **`DrawVector` 同步交入 `cmd.bounds`** 关键不变量；
  3. 明确 Slice 31D 保留现有严格 `Probe*` 语义并新增独立轻量读头接口；
  4. 校准双 32 行 DMA 实测数据表述（15.88/16.77 ms 与提交间隔 17.11/17.77 ms）并补充 `LayoutBitmapText` / `Spec 25` 核销项。
* **2026-11-25（v1 Draft）**：初版总纲起草。
