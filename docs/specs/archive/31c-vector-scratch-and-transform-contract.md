# Spec 31C：VectorScratch 可见宽度预检对齐与 Canvas 变换契约

- **Spec 编号**：Spec 31C（`docs/specs/31-c152-field-hardening-roadmap.md` 第三切片）
- **状态**：`Accepted`（已验收归档至 `docs/specs/archive/`）
- **所属 Phase**：v1.8 Field Hardening（Slice 31C）
- **前置阅读**：`AGENTS.md`、`docs/SPEC_PROTOCOL.md`、`docs/ARCHITECTURE.md`、`docs/L1_ARCHITECTURE.md`
- **依赖的已验收 Spec**：v1.7 基线（Spec 01–30，尤其是 Spec 14/19 Vector Engine、Spec 13/17/20 Canvas 变换栈与通用蒙版）

---

## 1. 范围与非目标（Scope & Non-Goals）

### 1.1 范围
本切片解决两项 L1 契约与容量正确性问题：
1. **`VectorScratch` 可见宽度预检与回放严格对齐（`src/render/vector_rasterizer.cc`、`src/render/software_rasterizer.cc`）**：
   - 在 `SoftwareRasterizer::MeasureVectorScratch` 中，将 `work.Build(cmd, viewport.width)` 收窄为 `work.Build(cmd, visible.width)`（其中 `visible = viewport.Intersect(cmd.clip).Intersect(cmd.bounds)`），避免窄矢量图元在宽屏下按整屏 `viewport.width` 虚高预留 `coverage` 缓冲；
   - **同步**在 `SoftwareRasterizer::DrawVector` 中将 `cmd.bounds` 交入 `visible`：
     `clip.Intersect(cmd.clip).Intersect(cmd.bounds).Intersect({origin.x, origin.y, target.width, target.height})`
     确保对任意 `clip ⊆ viewport` 的回放调用（含直接调用 `DrawVector` 或经由 `SoftwareRasterizer::Draw` / `Compositor` / `RenderToSurface`），回放期 `visible` 恒为预检期 `visible` 的子矩形，彻底消除“预检通过但回放 `coverage` 分配失败而静默丢绘制”的隐患。
2. **固化 `Canvas::PushTransform` 作用范围契约测试（`tests/unit/test_ergonomics.cc`、`tests/unit/test_vector.cc`）**：
   - `docs/L1_ARCHITECTURE.md` §3.4 已同步写明变换栈作用范围矩阵；本切片补充针对性单元测试，锁定“受变换栈影响”与“不受变换栈影响（维持屏幕坐标）”两类 API 的边界行为，防止后续演进误改语义。

### 1.2 非目标
* 不改变 `Canvas::PushTransform` 对任何既有绘制 API 的语义（不将变换栈扩展到 `FillRect`/`RoundRect`/`Line`/`Arc`/`Text`/`Blit`/`AlphaMask`/`Clip`）。
* 不修改 `DrawCmd` 布局或公开头文件（`include/` 零改动）。
* 不触碰 L2（`mcui::core`）与 L3（`mcui::kit`）任何文件。

---

## 2. 目录与文件清单

仅允许修改以下文件：
* `src/render/software_rasterizer.cc`
* `src/render/vector_rasterizer.cc`
* `tests/unit/test_vector.cc`
* `tests/unit/test_ergonomics.cc`

> `docs/L1_ARCHITECTURE.md` 已由 Architect 同步更新，Implementer 无需修改 `docs/` 或 `include/` 下任何文件；严格遵守 `AGENTS.md` §3.1 极简不变量注释规范。

---

## 3. 公开 API、数据结构与核心不变量

本切片无公开 API 与数据结构变更。

### 3.1 `MeasureVectorScratch` 与 `DrawVector` 严格上界不变量
1. **`SoftwareRasterizer::MeasureVectorScratch`（`src/render/vector_rasterizer.cc`）**：
   ```cpp
   bool SoftwareRasterizer::MeasureVectorScratch(const DrawCmd& cmd, const Rect& viewport) {
     const Rect visible = viewport.Intersect(cmd.clip).Intersect(cmd.bounds);
     VectorWorkspace work(vector_scratch_, cmd, visible);
     const bool fits = work.Build(cmd, visible.width);
     last_vector_scratch_peak_bytes_ = std::max(last_vector_scratch_peak_bytes_, work.arena.used());
     return fits;
   }
   ```
2. **`SoftwareRasterizer::DrawVector`（`src/render/software_rasterizer.cc`）**：
   ```cpp
   const Rect visible = clip.Intersect(cmd.clip)
                            .Intersect(cmd.bounds)
                            .Intersect({origin.x, origin.y, target.width, target.height});
   ```
3. **单调性与零静默丢绘制不变量**：
   - 对任意 `clip ⊆ viewport` 与任意目标表面矩形 `target_rect`，回放期 `draw_visible = clip ∩ cmd.clip ∩ cmd.bounds ∩ target_rect ⊆ viewport ∩ cmd.clip ∩ cmd.bounds = preflight_visible`；
   - 因此恒有 `draw_visible.width <= preflight_visible.width` 且 `draw_visible` 垂直区间落于 `preflight_visible` 内（回放期收集的边数 `N_draw <= N_preflight`）；
   - `VectorWorkspace::Build` 在 `ScratchArena` 中依次分配 `coverage`（4B 对齐）、可选 `stack`（4B 对齐）、`Edge`（4B 对齐）、`order`（指针齐：64 位 8B / 32 位 4B）与 `crossings`（4B 对齐）。由于向上取整对齐函数单调非降，故回放期 `work.arena.used() <= preflight_peak` 在 32 位与 64 位平台、奇偶裁剪宽度下**恒成立**。
   - 若 `PrepareFrame(list, viewport)` 返回 `RenderStatus::kOk` 且 `peak = LastVectorScratchPeakBytes()`，则当 `SetVectorScratch({buf, peak})` 时，任意 `clip ⊆ viewport` 的整帧直绘、水平条带、窄瓦片与奇偶宽度子裁剪回放均必成功绘制，不得静默丢弃；当 `SetVectorScratch({buf, peak - 1})` 时，`PrepareFrame` 必在首个 `BeginFrame`/`Present` 前返回 `RenderStatus::kScratchExhausted`。
   - 当 `cmd` 仅占据宽屏的一小段水平宽度（如 466×40 视口中宽 12 px 的路径）时，`LastVectorScratchPeakBytes()` 必显著小于按整屏 `viewport.width` 估算的覆盖度开销（减少约 `(viewport.width - visible.width) * sizeof(float)` 字节）。

### 3.2 `Canvas::PushTransform` 作用范围契约
与 `docs/L1_ARCHITECTURE.md` §3.4 严格一致：
* **受变换栈影响**：`BlitSurface`、`BlitSubSurface`、`BlitTransform`、`BlitNineSlice`、`AlphaMaskTransform`、`FillPath` / `StrokePath`（`MCUI_RENDER_VECTOR`）、以及 `CustomPixelPass` 边界（`MCUI_RENDER_EFFECTS`）。
* **不受变换栈影响（维持屏幕/设备坐标）**：`Clear`、`FillRect`、`RoundRect`、`Line`、`Arc`、`Text`（内置与 `BitmapFont`）、`TextTtf` / `TextTtfN`、`Blit`、`AlphaMask`、`SetClip` / `PushClip` / `EnterClipScope`、`SetAlphaMask`（`AlphaMaskDesc::origin`）。

---

## 4. 边界条件与错误处理

* 全程 `-fno-exceptions -fno-rtti`，零隐式堆分配。
* `visible.Empty()` 时：`PrepareFrame` 已跳过空可见矢量指令；`DrawVector` 入口 `if (visible.Empty() ...)` 直接返回，不调用 `RasterizeVector`。
* `MCUI_RENDER_VECTOR=OFF` 时：`MeasureVectorScratch` 与 `DrawVector` 均处于 `#if MCUI_RENDER_VECTOR` 内，零符号残留。
* 与 `MCUI_RENDER_EFFECTS` 同开时：`DrawVector` 尾部的 `ClearZeroCoverage(visible.x, paint.next_y, visible.Right(), visible.Bottom())` 仍严格在 `visible` 内运行，不越界。

---

## 5. 可执行验收标准（Acceptance Criteria）

1. **默认配置（`MCUI_RENDER_VECTOR=OFF`）零警告构建与全量单测**：
   ```bash
   cmake --preset headless
   cmake --build --preset headless
   ctest --preset headless --output-on-failure
   ```
   全目标零警告编译通过，全部测试项 100% 通过。
2. **矢量开启配置（`MCUI_RENDER_VECTOR=ON`）零警告构建与全量单测**：
   ```bash
   cmake -S . -B build/headless-vector -DCMAKE_BUILD_TYPE=Release -DMCUI_BUILD_HEADLESS=ON -DBUILD_TESTING=ON -DMCUI_RENDER_VECTOR=ON
   cmake --build build/headless-vector
   ctest --test-dir build/headless-vector --output-on-failure
   ```
   全目标零警告编译通过，全部测试项（含 `test_vector`）100% 通过。
3. **新增必填单元测试用例**：
   - `tests/unit/test_vector.cc`：
     1) **宽视口窄路径 scratch 收窄与精确边界回归**：在宽视口（例如 `466×40`）中录制窄路径（例如宽 `12 px`），验证 `LastVectorScratchPeakBytes()` 严格小于同路径但整屏宽路径的峰值（差值反映 `(wide - narrow) * sizeof(float)` 级别缩减）；随后以精确 `peak` 容量配置 `SetVectorScratch`，验证整帧、多窄条带（含奇数宽度裁剪，验证 64 位对齐单调性）回放像素完全一致且无静默丢绘，而 `peak - 1` 在 `PrepareFrame` 阶段即返回 `kScratchExhausted`；
     2) **矢量路径受 `Canvas::PushTransform` 影响**：验证 `PushTransform(Matrix2D::Translate(...))` 作用于 `FillPath` 与 `StrokePath` 的像素落点与 `cmd.bounds`，并在 `PopTransform` / `ExitClipScope` 后恢复。
   - `tests/unit/test_ergonomics.cc`：
     1) **`Canvas::PushTransform` 作用范围矩阵回归**：在非单位 `PushTransform(Matrix2D::Translate(dx, dy))` 生效期间，分别验证：
        - `BlitSurface`、`BlitSubSurface`、`BlitTransform`、`BlitNineSlice`、`AlphaMaskTransform` 的落点/包围盒发生预期平移；
        - `FillRect`、`RoundRect`、`Line`、`Arc`、`Text`、`Blit`、`AlphaMask` 以及 `SetClip` / `PushClip` / `SetAlphaMask` 均维持屏幕坐标不变；
        - `EnterClipScope` / `ExitClipScope` 正确隔离并恢复变换栈深度与矩阵。
4. **合规自检**：
   - 确认 4 个改动文件符合 `AGENTS.md` §3.1 极简不变量注释规范；
   - 确认 `include/` 零改动、未破坏三层单向依赖、热路径零隐式堆分配；
   - 确认本轮仅修改第 2 节清单内 4 个文件（不回退或触碰工作区中已有的 31A/31B 改动与 Spec/架构文档）。

---

## 6. 变更日志（Changelog）

* **2026-11-25**：冻结 Spec 31C 为 `Ready`；Architect 已同步在 `docs/L1_ARCHITECTURE.md` §3.4 补全 `Canvas::PushTransform` 作用范围契约。
